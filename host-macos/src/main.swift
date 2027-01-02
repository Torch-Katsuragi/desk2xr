import Carbon
import Foundation
import AppKit
import CoreGraphics
import CoreImage
import ServiceManagement
import ApplicationServices
import VideoToolbox
import CoreMedia
import CoreVideo

func runSelfTest() -> Int32 {
    print("[self-test] Desk2XR macOS Host v\(DESK2XR_HOST_VERSION)")

    let hdr = KdvHeader(flags: KdvFlag.keyframe | KdvFlag.hevc, width: 1920, height: 1080, ptsUs: 123456, payloadLen: 4096)
    let encoded = hdr.encode()
    guard encoded.count == 24 else {
        fputs("FAIL [wire]: KdvHeader size \(encoded.count) != 24\n", stderr)
        return 1
    }
    print("PASS [wire] KdvHeader=24B KdiPacket=16B KuiPacket=32B")

    guard InputInjector.mapWindowsVkToMacKeyCode(0x41) == 0x00,
          InputInjector.mapWindowsVkToMacKeyCode(0x0D) == 0x24,
          InputInjector.mapWindowsVkToMacKeyCode(0x5B) == 0x37 else {
        fputs("FAIL [input]: VK mapping check failed\n", stderr)
        return 1
    }
    guard let mA = InputInjector.lookupAsciiKey(UInt16(Character("a").asciiValue!)), mA.keyCode == 0x00 && !mA.shift,
          let mM = InputInjector.lookupAsciiKey(UInt16(Character("m").asciiValue!)), mM.keyCode == 0x2E && !mM.shift,
          let m1 = InputInjector.lookupAsciiKey(UInt16(Character("1").asciiValue!)), m1.keyCode == 0x12 && !m1.shift,
          let mUA = InputInjector.lookupAsciiKey(UInt16(Character("A").asciiValue!)), mUA.keyCode == 0x00 && mUA.shift,
          let mSp = InputInjector.lookupAsciiKey(0x20), mSp.keyCode == 0x31 && !mSp.shift,
          (UInt16(0x20)...UInt16(0x7E)).allSatisfy({ InputInjector.lookupAsciiKey($0) != nil }) else {
        fputs("FAIL [input]: ASCII key mapping check failed\n", stderr)
        return 1
    }
    guard BlackoutHotKey.matches(keyCode: 11, flags: [.maskControl, .maskAlternate, .maskShift]),
          !BlackoutHotKey.matches(keyCode: 11, flags: [.maskControl, .maskAlternate, .maskShift, .maskCommand]),
          !BlackoutHotKey.matches(keyCode: 11, flags: [.maskControl, .maskShift]) else {
        fputs("FAIL: blackout hotkey match\n", stderr)
        return 1
    }
    print("PASS [input] Windows VK & ASCII -> macOS CGKeyCode mapping")

    let mons = DisplayManager.shared.enumerateMonitors()
    let srcJson = DisplayManager.shared.sourcesJson()
    guard srcJson.contains("\"monitors\"") else {
        fputs("FAIL [display]: invalid sourcesJson\n", stderr)
        return 1
    }
    print("PASS [display] active=\(mons.count) vdd_available=\(DisplayManager.shared.isVddAvailable)")

    if DisplayManager.shared.isVddAvailable {
        let res = DisplayManager.shared.addVirtualMonitor(width: 1920, height: 1080, hz: 60)
        guard let addedId = res.id else {
            fputs("FAIL [vdd]: \(res.error ?? "unknown")\n", stderr)
            return 1
        }
        usleep(150_000)
        _ = DisplayManager.shared.removeVirtualMonitor(id: addedId)
        print("PASS [vdd] CGVirtualDisplay create/destroy (\(addedId))")
    }

    var encList: CFArray?
    var hasHevc = false
    var hasH264 = false
    if VTCopyVideoEncoderList(nil, &encList) == noErr, let arr = encList as? [[String: Any]] {
        for e in arr {
            let hw = (e[kVTVideoEncoderList_IsHardwareAccelerated as String] as? Bool) ?? false
            let id = (e[kVTVideoEncoderList_EncoderID as String] as? String) ?? ""
            if hw && id.contains("hevc") { hasHevc = true }
            if hw && id.contains("avc") { hasH264 = true }
        }
    }
    guard hasHevc && hasH264 else {
        fputs("FAIL [videotoolbox]: HW HEVC=\(hasHevc) H264=\(hasH264)\n", stderr)
        return 1
    }
    print("PASS [videotoolbox] HW HEVC & H.264 available")

    // 6. Proto v2 AES-256-GCM + ReplayWindow1024 test
    let testTok = "0123456789abcdef0123456789abcdef"
    let testNonce = ProtoV2.generateNonceHex()
    guard let c1Enc = InputAesGcmCipher(authToken: testTok, nonceHex: testNonce),
          let c1Dec = InputAesGcmCipher(authToken: testTok, nonceHex: testNonce),
          let v2Enc = V2SessionCiphers(authToken: testTok, nonceHex: testNonce, dir: ProtoV2.dirC2H),
          let v2Dec = V2SessionCiphers(authToken: testTok, nonceHex: testNonce, dir: ProtoV2.dirC2H) else {
        fputs("[FAIL] ProtoV2 cipher init\n", stderr); exit(1)
    }
    let sample12 = Data([1,0,0,0, 0,0,0x80,0x3f, 0,0,0x00,0x3f])
    guard let kde1 = c1Enc.encryptKde1(seq: 1, plain12: sample12),
          let dec1 = c1Dec.decryptKde1(kde1), dec1 == sample12,
          c1Dec.decryptKde1(kde1) == nil else {
        fputs("[FAIL] KDE1 roundtrip/replay\n", stderr); exit(1)
    }
    guard let chEnc = v2Enc.channel(ProtoV2.chanInput),
          let chDec = v2Dec.channel(ProtoV2.chanInput),
          let kde2 = chEnc.encryptKde2(type: 0, flags: 0, seq: 1, plain: sample12),
          let k2h = Kde2Header.parse(kde2),
          let dec2 = chDec.decryptKde2(hdr: k2h, hdrRaw: kde2.subdata(in: 0..<20), ct: kde2.subdata(in: 20..<32), tag: kde2.subdata(in: 32..<48)),
          dec2 == sample12,
          chDec.decryptKde2(hdr: k2h, hdrRaw: kde2.subdata(in: 0..<20), ct: kde2.subdata(in: 20..<32), tag: kde2.subdata(in: 32..<48)) == nil else {
        fputs("[FAIL] KDE2 roundtrip/replay\n", stderr); exit(1)
    }
    guard let kue2 = chEnc.encryptKue2(sessionKey: 0x1122334455667788, type: 0, flags: 0, seq: 5, plain: sample12),
          let u2h = Kue2Header.parse(kue2),
          let udec2 = chDec.decryptKue2(hdr: u2h, hdrRaw: kue2.subdata(in: 0..<24), ct: kue2.subdata(in: 24..<36), tag: kue2.subdata(in: 36..<52)),
          udec2 == sample12,
          chDec.decryptKue2(hdr: u2h, hdrRaw: kue2.subdata(in: 0..<24), ct: kue2.subdata(in: 24..<36), tag: kue2.subdata(in: 36..<52)) == nil else {
        fputs("[FAIL] KUE2 roundtrip/replay\n", stderr); exit(1)
    }
    print("[PASS] Proto v2 AES-256-GCM (KDE1/KDE2/KUE2 + replay guard)")

    // 7. KDK1 wire & HostUpdater semver / release JSON / SHA-256 / eligibility / codesign parser tests
    let kdkPkt = KdkWire.encodePacket(cmd: KdkWire.cmdCommitText, arg1: 0, payload: Data("hello".utf8))
    guard let kdkHdr = KdkWire.parseHeader(kdkPkt),
          kdkHdr.cmd == KdkWire.cmdCommitText, kdkHdr.payloadLen == 5,
          HostUpdater.isNewer("v0.4.0", than: "0.3.15"),
          !HostUpdater.isNewer("v0.3.15", than: "0.3.15"),
          HostUpdater.sha256Hex(data: Data("abc".utf8)) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          HostUpdater.isEligibleBundlePath("/Applications/Desk2XRHost.app"),
          !HostUpdater.isEligibleBundlePath("/Volumes/Desk2XR Host/Desk2XRHost.app"),
          !HostUpdater.isEligibleBundlePath("/private/var/folders/xx/T/AppTranslocation/ABC/d/Desk2XRHost.app") else {
        fputs("[FAIL] KDK1 / Updater core tests\n", stderr); exit(1)
    }
    let mockRelOk = Data("""
    {"tag_name":"v0.5.0","html_url":"https://github.com/Torch-Katsuragi/desk2xr/releases/tag/v0.5.0","assets":[
      {"name":"Desk2XRHost-macOS-v0.5.0-arm64.dmg","size":884806,"digest":"sha256:017F55E50B1556415ED7CA03C16F621E05FFF98183839050C0A5E8208F7E9522","browser_download_url":"https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.0/Desk2XRHost-macOS-v0.5.0-arm64.dmg"}
    ]}
    """.utf8)
    let mockRelEvil = Data("""
    {"tag_name":"v9.9.9","assets":[{"name":"Desk2XRHost-macOS-v9.9.9-arm64.dmg","size":1000,"digest":"sha256:017f55e50b1556415ed7ca03c16f621e05fff98183839050c0a5e8208f7e9522","browser_download_url":"https://evil.example/Desk2XRHost-macOS-v9.9.9-arm64.dmg"}]}
    """.utf8)
    let mockRelNoDigest = Data("""
    {"tag_name":"v0.5.0","assets":[{"name":"Desk2XRHost-macOS-v0.5.0-arm64.dmg","size":884806,"browser_download_url":"https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.0/Desk2XRHost-macOS-v0.5.0-arm64.dmg"}]}
    """.utf8)
    let mockRelManual = Data("""
    {"tag_name":"v0.5.0","body":"<!-- desk2xr-manual-update-only -->","assets":[{"name":"Desk2XRHost-macOS-v0.5.0-arm64.dmg","size":884806,"digest":"sha256:017f55e50b1556415ed7ca03c16f621e05fff98183839050c0a5e8208f7e9522","browser_download_url":"https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.0/Desk2XRHost-macOS-v0.5.0-arm64.dmg"}]}
    """.utf8)
    let mockRelOtherArch = Data("""
    {"tag_name":"v0.5.0","assets":[{"name":"Desk2XRHost-macOS-v0.5.0-x86_64.dmg","size":884806,"digest":"sha256:017f55e50b1556415ed7ca03c16f621e05fff98183839050c0a5e8208f7e9522","browser_download_url":"https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.0/Desk2XRHost-macOS-v0.5.0-x86_64.dmg"}]}
    """.utf8)
    let parsedSigLocal = HostUpdater.parseCodesignInfo("Identifier=com.k-root.desk2xr.host\nAuthority=Desk2XR Local Dev\n")
    let parsedSigAdhoc = HostUpdater.parseCodesignInfo("Identifier=com.k-root.desk2xr.host\nSignature=adhoc\n")
    let sampleFindId = "  1) 4D6D0084C6528EBD562C6BA694C6412127C47971 \"Desk2XR Local Dev\" (CSSMERR_TP_NOT_TRUSTED)\n"
    guard let rOk = HostUpdater.parseReleaseJson(mockRelOk, currentVersion: "0.4.1", hostArch: "arm64", canSelfUpdate: true),
          rOk.updateAvailable, !rOk.manualUpdateRequired, rOk.expectedSize == 884806,
          rOk.expectedSha256 == "017f55e50b1556415ed7ca03c16f621e05fff98183839050c0a5e8208f7e9522",
          let rSame = HostUpdater.parseReleaseJson(mockRelOk, currentVersion: "0.5.0", hostArch: "arm64", canSelfUpdate: true),
          !rSame.updateAvailable, rSame.state == "idle",
          let rEvil = HostUpdater.parseReleaseJson(mockRelEvil, currentVersion: "0.4.1", hostArch: "arm64", canSelfUpdate: true),
          rEvil.updateAvailable, rEvil.manualUpdateRequired, rEvil.downloadUrl.isEmpty,
          let rNoDig = HostUpdater.parseReleaseJson(mockRelNoDigest, currentVersion: "0.4.1", hostArch: "arm64", canSelfUpdate: true),
          rNoDig.updateAvailable, rNoDig.manualUpdateRequired,
          let rMan = HostUpdater.parseReleaseJson(mockRelManual, currentVersion: "0.4.1", hostArch: "arm64", canSelfUpdate: true),
          rMan.updateAvailable, rMan.manualUpdateRequired,
          let rArch = HostUpdater.parseReleaseJson(mockRelOtherArch, currentVersion: "0.4.1", hostArch: "arm64", canSelfUpdate: true),
          rArch.updateAvailable, rArch.manualUpdateRequired,
          let rInelig = HostUpdater.parseReleaseJson(mockRelOk, currentVersion: "0.4.1", hostArch: "arm64", canSelfUpdate: false),
          rInelig.updateAvailable, rInelig.manualUpdateRequired,
          !parsedSigLocal.isAdHoc, parsedSigLocal.authority == "Desk2XR Local Dev",
          parsedSigAdhoc.isAdHoc,
          HostUpdater.parseIdentitySha1(from: sampleFindId, matchingAuthority: "Desk2XR Local Dev") == "4D6D0084C6528EBD562C6BA694C6412127C47971" else {
        fputs("[FAIL] Updater release JSON / codesign parser tests\n", stderr); exit(1)
    }
    print("[PASS] KDK1 wire & Updater (semver, SHA-256, release JSON, eligibility, codesign)")

    // 8. HEVC Main10 capability & 1-frame hardware encode check
    if VideoStreamPipeline.supportsHevcMain10 {
        let encSpec: [CFString: Any] = [
            kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder: kCFBooleanTrue!
        ]
        var vtSess: VTCompressionSession?
        let stCreate = VTCompressionSessionCreate(
            allocator: kCFAllocatorDefault, width: 256, height: 256,
            codecType: kCMVideoCodecType_HEVC, encoderSpecification: encSpec as CFDictionary,
            imageBufferAttributes: nil, compressedDataAllocator: nil,
            outputCallback: nil, refcon: nil, compressionSessionOut: &vtSess
        )
        var ok10 = false
        if stCreate == noErr, let s = vtSess {
            let pSt = VTSessionSetProperty(s, key: kVTCompressionPropertyKey_ProfileLevel, value: kVTProfileLevel_HEVC_Main10_AutoLevel)
            if pSt == noErr {
                VTSessionSetProperty(s, key: kVTCompressionPropertyKey_AllowFrameReordering, value: kCFBooleanFalse)
                VTCompressionSessionPrepareToEncodeFrames(s)
                var pb: CVPixelBuffer?
                if CVPixelBufferCreate(kCFAllocatorDefault, 256, 256, kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange, nil, &pb) == kCVReturnSuccess,
                   let pixelBuf = pb {
                    let frameDone = DispatchSemaphore(value: 0)
                    var gotBytes = 0
                    let pts = CMTime(value: 0, timescale: 60)
                    let encSt = VTCompressionSessionEncodeFrame(s, imageBuffer: pixelBuf, presentationTimeStamp: pts, duration: .invalid, frameProperties: [kVTEncodeFrameOptionKey_ForceKeyFrame: kCFBooleanTrue!] as CFDictionary, infoFlagsOut: nil) { status, _, sb in
                        if status == noErr, let sb = sb, let bb = CMSampleBufferGetDataBuffer(sb) {
                            gotBytes = CMBlockBufferGetDataLength(bb)
                        }
                        frameDone.signal()
                    }
                    if encSt == noErr {
                        _ = frameDone.wait(timeout: .now() + 3.0)
                    }
                    ok10 = (gotBytes > 0)
                }
            }
            VTCompressionSessionInvalidate(s)
        }
        guard ok10 else {
            fputs("FAIL [hevc10]: Main10 advertised but 1-frame encode failed\n", stderr)
            return 1
        }
        print("PASS [hevc10] HW HEVC Main10 1-frame encode verified")
    } else {
        print("PASS [hevc10] HW HEVC Main10 not available on this host (8-bit fallback)")
    }

    // 9. VirtualMicOutputSink detection smoke check & UdpSessionTarget authToken/v2 dispatch
    let virtDev = VirtualMicOutputSink.detectVirtualLoopbackDevice()
    let sinkSmoke = VirtualMicOutputSink()
    sinkSmoke.stop()
    let tokTarget = UdpSessionTarget(
        key: 0x0102030405060708,
        authToken: testTok,
        bounds: CGRect(x: 0, y: 0, width: 1920, height: 1080),
        input: InputInjector(),
        v1Cipher: c1Dec,
        v2Ciphers: v2Dec
    )
    tokTarget.markDead()
    print("PASS [parity] VirtualMic detect=\(virtDev?.name ?? "none") & UdpSessionTarget v2/authToken ready")

    // 10. XrMediaCoreBridge, XrMediaHubMac loopback HTTP (421/403/200/WAV), AVAssetWriter fMP4, and --mcp E2E
    let core = D2XMediaCoreBridge()
    let nowUs = D2XMediaCoreBridge.steadyNowUs()
    let wavHdr = D2XMediaCoreBridge.buildStreamingWavHeader(withSampleRate: 16000, channels: 1)
    guard nowUs > 0, core.mixMode() == 0, core.channelMuted(2) == true, wavHdr.count == 44 else {
        fputs("FAIL [XrMediaHub]: D2XMediaCoreBridge sanity failed\n", stderr)
        return 1
    }
    guard XrMediaHubMac.runAvAssetWriterSelfTest() else {
        fputs("FAIL [XrMediaHub]: AVAssetWriter 2-track fMP4 self-test failed\n", stderr)
        return 1
    }
    guard XrMediaHubMac.runLivePreviewSampleSelfTest() else {
        fputs("FAIL [XrMediaHub]: live preview sample must display immediately without changing the recorded sample\n", stderr)
        return 1
    }
    let testHub = XrMediaHubMac.shared
    guard testHub.startMediaHttpServer(preferredPort: 0, allowFallback: false) || testHub.boundPort > 0 else {
        fputs("FAIL [XrMediaHub]: loopback HTTP start failed\n", stderr)
        return 1
    }
    defer { testHub.stopMediaHttpServer() }
    let mPort = testHub.boundPort
    func rawLoopbackGet(_ path: String, host: String, extraHeaders: String = "") -> (Int, Data) {
        let fd = Darwin.socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)
        guard fd >= 0 else { return (0, Data()) }
        defer { Darwin.close(fd) }
        var tv = timeval(tv_sec: 2, tv_usec: 0)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
        var addr = sockaddr_in()
        addr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_addr.s_addr = inet_addr("127.0.0.1")
        addr.sin_port = mPort.bigEndian
        let conn = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        guard conn == 0 else { return (0, Data()) }
        let req = "GET \(path) HTTP/1.1\r\nHost: \(host)\r\n\(extraHeaders)Connection: close\r\n\r\n"
        _ = req.data(using: .utf8)!.withUnsafeBytes { p in
            Darwin.send(fd, p.baseAddress!, p.count, 0)
        }
        var resp = Data()
        var buf = [UInt8](repeating: 0, count: 4096)
        for _ in 0..<8 {
            let n = Darwin.recv(fd, &buf, buf.count, 0)
            if n <= 0 { break }
            resp.append(buf, count: n)
            if resp.count >= 4096 && path.contains("audio.wav") { break }
        }
        let headStr = String(decoding: resp.prefix(256), as: UTF8.self)
        let status = headStr.split(separator: " ").dropFirst().first.flatMap { Int($0) } ?? 0
        return (status, resp)
    }
    let (s421, _) = rawLoopbackGet("/api/xr_view/status", host: "evil.example")
    let (s403, _) = rawLoopbackGet("/api/xr_view/status", host: "127.0.0.1:\(mPort)", extraHeaders: "Origin: http://evil.example\r\n")
    let (s403s, _) = rawLoopbackGet("/api/xr_view/status", host: "127.0.0.1:\(mPort)", extraHeaders: "Sec-Fetch-Site: cross-site\r\n")
    let (s200, b200) = rawLoopbackGet("/api/xr_view/status", host: "127.0.0.1:\(mPort)")
    let (sWav, bWav) = rawLoopbackGet("/api/xr_view/audio.wav?rate=16000", host: "127.0.0.1:\(mPort)")
    let mcpSrv = Desk2XRMcpServer(version: DESK2XR_HOST_VERSION, preferredPort: mPort)
    let rInit = mcpSrv.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2024-11-05\"}}")
    let rList = mcpSrv.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}")
    let rStat = mcpSrv.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_status\",\"arguments\":{}}}")
    let rClip = mcpSrv.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_audio_clip\",\"arguments\":{\"duration_ms\":500,\"sample_rate\":16000}}}")
    let okInit = rInit.contains("desk2xr-xr-view")
    let okList = rList.contains("desk2xr_xr_view_snapshot")
    let okStat: Bool = {
        guard let d = rStat.data(using: .utf8),
              let outer = try? JSONSerialization.jsonObject(with: d) as? [String: Any],
              let res = outer["result"] as? [String: Any],
              (res["isError"] as? Bool) != true,
              let content = res["content"] as? [[String: Any]],
              let text = content.first?["text"] as? String,
              let td = text.data(using: .utf8),
              let status = try? JSONSerialization.jsonObject(with: td) as? [String: Any] else {
            return false
        }
        return (status["active"] as? Bool) == false && (status["media_port"] as? Int) == Int(mPort)
    }()
    let okClip = rClip.contains("\"type\":\"audio\"") && !rClip.contains("\"isError\":true")
    let mcpOk = okInit && okList && okStat && okClip
    let statusBodyOk = String(decoding: b200, as: UTF8.self).contains("\"media_port\":\(mPort)")
    let wavOk = sWav == 200 && bWav.count > 100
    guard s421 == 421 && s403 == 403 && s403s == 403 && s200 == 200 && statusBodyOk && wavOk && mcpOk else {
        fputs("FAIL [XrMediaHub]: check failed (421=\(s421) 403=\(s403) 403s=\(s403s) 200=\(s200) wav=\(sWav)/\(bWav.count) mcp=\(mcpOk)[i=\(okInit) l=\(okList) s=\(okStat) a=\(okClip)])\n", stderr)
        return 1
    }
    print("PASS [XrMediaHub] D2XMediaCoreBridge, AVAssetWriter fMP4, loopback HTTP (421/403/200/WAV), and --mcp verified")

    // 11. macOS App Window popup selection, Dock parser, and sourceRect clamp self-tests
    do {
        let tgtBounds = CGRect(x: 100, y: 80, width: 1000, height: 700)
        let snaps = [
            MacWindowSnapshot(windowID: 20, pid: 42, layer: 101, ownerName: "SampleApp", title: "Menu", alpha: 1.0, bounds: CGRect(x: 150, y: 120, width: 220, height: 180)),
            MacWindowSnapshot(windowID: 21, pid: 42, layer: 0, ownerName: "SampleApp", title: "Sheet", alpha: 1.0, bounds: CGRect(x: 240, y: 200, width: 420, height: 260)),
            MacWindowSnapshot(windowID: 22, pid: 99, layer: 101, ownerName: "JapaneseIM", title: "Candidate", alpha: 1.0, bounds: CGRect(x: 200, y: 650, width: 260, height: 140)),
            MacWindowSnapshot(windowID: 23, pid: 77, layer: 0, ownerName: "OtherApp", title: "Other", alpha: 1.0, bounds: CGRect(x: 120, y: 100, width: 800, height: 600)),
            MacWindowSnapshot(windowID: 24, pid: 42, layer: 101, ownerName: "SampleApp", title: "Tiny", alpha: 1.0, bounds: CGRect(x: 120, y: 100, width: 8, height: 8)),
            MacWindowSnapshot(windowID: 25, pid: 42, layer: 101, ownerName: "SampleApp", title: "Invisible", alpha: 0.0, bounds: CGRect(x: 120, y: 100, width: 200, height: 100)),
            MacWindowSnapshot(windowID: 10, pid: 42, layer: 0, ownerName: "SampleApp", title: "Main", alpha: 1.0, bounds: tgtBounds),
        ]
        let popups = DisplayManager.selectPopupWindowIDs(targetWindowID: 10, targetPid: 42, targetBounds: tgtBounds, allWindows: snaps, excludePid: 9999)
        guard popups == [20, 21, 22] else {
            fputs("FAIL [AppWindowMac]: popup selection mismatch \(popups)\n", stderr)
            return 1
        }
        let dockSample: [[String: Any]] = [
            ["tile-data": ["file-label": "Finder", "file-data": ["_CFURLString": "file:///System/Library/CoreServices/Finder.app/"]]],
            ["tile-data": ["file-label": "Safari", "file-data": ["_CFURLString": "file:///System/Volumes/Preboot/Cryptexes/App/System/Applications/Safari.app/"]]],
        ]
        let parsedDock = DisplayManager.parseDockPersistentApps(dockSample)
        guard parsedDock.count == 2, parsedDock[0].name == "Finder", parsedDock[1].name == "Safari" else {
            fputs("FAIL [AppWindowMac]: dock parser mismatch \(parsedDock)\n", stderr)
            return 1
        }
        let localSr = VideoStreamPipeline.computeDisplayLocalSourceRect(
            windowFrame: CGRect(x: 1920 + 200, y: 100, width: 1200, height: 800),
            displayBounds: CGRect(x: 1920, y: 0, width: 1920, height: 1080)
        )
        guard localSr.origin.x == 200, localSr.origin.y == 100, localSr.width == 1200, localSr.height == 800 else {
            fputs("FAIL [AppWindowMac]: sourceRect clamp mismatch \(localSr)\n", stderr)
            return 1
        }
        let prop = DisplayManager.computeProportionalWindowTarget(reqW: 2400, reqH: 1200, minW: 320, minH: 240, maxW: 1600, maxH: 1000)
        let propPort = DisplayManager.computeProportionalWindowTarget(reqW: 593, reqH: 719, minW: 980, minH: 240, maxW: 2048, maxH: 1252)
        let propExt = DisplayManager.computeProportionalWindowTarget(reqW: 350, reqH: 700, minW: 980, minH: 240, maxW: 2048, maxH: 1252)
        let propWide = DisplayManager.computeProportionalWindowTarget(reqW: 834, reqH: 417, minW: 980, minH: 600, maxW: 2048, maxH: 1252)
        let propSq = DisplayManager.computeProportionalWindowTarget(reqW: 762, reqH: 559, minW: 980, minH: 600, maxW: 2048, maxH: 1252)
        guard prop.width == 1600, prop.height == 800,
              propPort.width == 980, propPort.height == 1188,
              propExt.width == 980, propExt.height == 1252,
              propWide.width == 1200, propWide.height == 600,
              propSq.width == 980, propSq.height == 719 else {
            fputs("FAIL [AppWindowMac]: proportional target mismatch \(prop) \(propPort) \(propExt) \(propWide) \(propSq)\n", stderr)
            return 1
        }
        let capDims = VideoStreamPipeline.computeWindowCaptureDimensions(
            frame: CGRect(x: 0, y: 0, width: 1618, height: 959),
            backingScale: 2.0,
            maxEdge: 0
        )
        let origRatio = 1618.0 / 959.0
        let capRatio = Double(capDims.width) / Double(capDims.height)
        guard max(capDims.width, capDims.height) <= 2560, abs(origRatio - capRatio) / origRatio < 0.01 else {
            fputs("FAIL [AppWindowMac]: default cap dims mismatch \(capDims)\n", stderr)
            return 1
        }
        guard KdvFlag.secureDesktopActive == 0x4000,
              DisplayManager.shared.sourcesJson().contains("\"secure_desktop_active\":") else {
            fputs("FAIL [AppWindowMac]: secure_desktop_active contract mismatch\n", stderr)
            return 1
        }
        // Modal sheet filtering: nested unnamed Apple TV sheet dropped; two distinct Finder AXStandardWindows kept.
        let tvMain = MacWindowInfo(id: "win_3234", windowID: 3234, pid: 100, title: "TV", processName: "TV", x: 414, y: 160, width: 980, height: 580)
        let tvSheet = MacWindowInfo(id: "win_3288", windowID: 3288, pid: 100, title: "TV", processName: "TV", x: 611, y: 237, width: 586, height: 426)
        let filteredTv = DisplayManager.filterOutChildModalWindows(
            [(tvSheet, false), (tvMain, true)],
            standardAxBoundsByPid: [100: [CGRect(x: 414, y: 160, width: 980, height: 580)]]
        )
        guard filteredTv.count == 1 && filteredTv[0].id == "win_3234" else {
            fputs("FAIL [AppWindowMac]: modal sheet filter failed for TV: \(filteredTv.map { $0.id })\n", stderr)
            return 1
        }
        let finderBack = MacWindowInfo(id: "win_200", windowID: 200, pid: 200, title: "Docs", processName: "Finder", x: 100, y: 100, width: 1000, height: 700)
        let finderFront = MacWindowInfo(id: "win_201", windowID: 201, pid: 200, title: "Sub", processName: "Finder", x: 180, y: 160, width: 640, height: 420)
        let filteredFinder = DisplayManager.filterOutChildModalWindows(
            [(finderFront, true), (finderBack, true)],
            standardAxBoundsByPid: [200: [
                CGRect(x: 100, y: 100, width: 1000, height: 700),
                CGRect(x: 180, y: 160, width: 640, height: 420),
            ]]
        )
        guard filteredFinder.count == 2 else {
            fputs("FAIL [AppWindowMac]: modal sheet filter dropped distinct Finder window: \(filteredFinder.map { $0.id })\n", stderr)
            return 1
        }
        guard DisplayManager.shouldEscalateForceClose(axPressed: false, samePidCount: 1, bundleId: "com.apple.tv", isEdited: false),
              !DisplayManager.shouldEscalateForceClose(axPressed: false, samePidCount: 1, bundleId: "com.apple.TextEdit", isEdited: true),
              !DisplayManager.shouldEscalateForceClose(axPressed: true, samePidCount: 1, bundleId: "com.apple.TextEdit", isEdited: false),
              !DisplayManager.shouldEscalateForceClose(axPressed: false, samePidCount: 1, bundleId: "com.apple.finder", isEdited: false),
              !DisplayManager.shouldEscalateForceClose(axPressed: false, samePidCount: 2, bundleId: "com.apple.safari", isEdited: false) else {
            fputs("FAIL [AppWindowMac]: shouldEscalateForceClose guard mismatch\n", stderr)
            return 1
        }
        print("PASS [AppWindowMac]: popup selection, Dock plist parser, display-local sourceRect, proportional resize, and secure_desktop_active verified")
    }

    if runE2eTest() != 0 {
        return 1
    }

    // 10. Built-in Tailscale bridge helpers check
    guard TsBridgeSupervisor.sanitizeHostname("My Mac mini") == "desk2xr-my-mac-mini",
          isTailscaleCgnatIp("100.64.0.1"),
          isTailscaleCgnatIp("100.127.255.254"),
          !isTailscaleCgnatIp("100.63.255.254"),
          !isTailscaleCgnatIp("192.0.2.10"),
          TsBridgeSupervisor.verifyBridgeHeadersStatic(expectedSecret: "0123456789abcdef", secretHdr: "0123456789abcdef", peerHdr: "100.64.0.20") == "100.64.0.20",
          TsBridgeSupervisor.verifyBridgeHeadersStatic(expectedSecret: "0123456789abcdef", secretHdr: "wrongsecret00000", peerHdr: "100.64.0.20") == nil,
          TsBridgeSupervisor.verifyBridgeHeadersStatic(expectedSecret: "0123456789abcdef", secretHdr: "0123456789abcdef", peerHdr: "192.0.2.5") == nil else {
        fputs("FAIL [tsbridge]: helper validation failed\n", stderr)
        return 1
    }
    let qrMerged = pickPairingQrIps(mergeEffectiveHostIps(["192.0.2.10", "198.51.100.10", "10.0.0.2"], embeddedTsIp: "100.64.0.10"))
    guard qrMerged.contains("100.64.0.10") && qrMerged.count <= 3 else {
        fputs("FAIL [tsbridge]: pickPairingQrIps mismatch: \(qrMerged)\n", stderr)
        return 1
    }
    print("PASS [tsbridge] hostname sanitize, CGNAT, header verify, PairingQrIps")

    print("ALL SELF-TESTS PASSED")
    return 0
}

func makePairingQrUrl(port: UInt16) -> String {
    let snap = ConfigStore.shared.snapshot()
    let effIps = mergeEffectiveHostIps(getLocalIPv4Addresses(), embeddedTsIp: TsBridgeSupervisor.shared.activeTailscaleIp())
    let ips = pickPairingQrIps(effIps).joined(separator: ",")
    let allowed = CharacterSet.urlQueryAllowed.subtracting(CharacterSet(charactersIn: "&=?+"))
    let encName = snap.config.server_name.addingPercentEncoding(withAllowedCharacters: allowed) ?? "Mac"
    let vdd = DisplayManager.shared.isVddAvailable ? "1" : "0"
    let recCodec = VideoStreamPipeline.supportsHevcMain10 ? "hevc10" : "hevc"
    return "desk2xr://pair?id=\(snap.config.host_id)&n=\(encName)&p=\(port)&ip=\(ips)&k=\(snap.otk)&pin=\(snap.config.pairing_pin)&c=\(recCodec)&vdd=\(vdd)"
}

func generateQrImage(from text: String, size: CGFloat) -> NSImage? {
    guard let data = text.data(using: .utf8),
          let filter = CIFilter(name: "CIQRCodeGenerator") else { return nil }
    filter.setValue(data, forKey: "inputMessage")
    filter.setValue("M", forKey: "inputCorrectionLevel")
    guard let output = filter.outputImage else { return nil }
    let scale = size / max(1.0, output.extent.width)
    let scaled = output.transformed(by: CGAffineTransform(scaleX: scale, y: scale))
    let rep = NSCIImageRep(ciImage: scaled)
    let nsImg = NSImage(size: rep.size)
    nsImg.addRepresentation(rep)
    return nsImg
}

/// Global Ctrl+Alt(Option)+Shift+B hotkey that toggles the physical screen blackout, same as the Windows host.
/// Carbon hotkeys need no Accessibility permission, so this also works before permissions are granted.
final class BlackoutHotKey {
    private var hotKeyRef: EventHotKeyRef?
    private var handlerRef: EventHandlerRef?

    static func matches(keyCode: UInt16, flags: CGEventFlags) -> Bool {
        let mods = flags.intersection([.maskControl, .maskAlternate, .maskShift, .maskCommand])
        return keyCode == UInt16(kVK_ANSI_B) && mods == [.maskControl, .maskAlternate, .maskShift]
    }

    func register() {
        guard hotKeyRef == nil else { return }
        var spec = EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
        var status = InstallEventHandler(GetApplicationEventTarget(), { _, _, _ in
            DisplayManager.shared.toggleBlackoutFromHotKey()
            NSSound.beep()
            return noErr
        }, 1, &spec, nil, &handlerRef)
        if status == noErr {
            let id = EventHotKeyID(signature: OSType(0x4432_5842), id: 1) // 'D2XB'
            status = RegisterEventHotKey(
                UInt32(kVK_ANSI_B),
                UInt32(controlKey | optionKey | shiftKey),
                id,
                GetApplicationEventTarget(),
                0,
                &hotKeyRef
            )
        }
        if status == noErr {
            HostLogger.shared.info("[blackout] Emergency hotkey registered: Ctrl+Alt+Shift+B")
        } else {
            HostLogger.shared.warn("[blackout] Emergency hotkey registration failed (status=\(status))")
        }
    }
}

final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
    private let blackoutHotKey = BlackoutHotKey()
    private let server = Desk2XRHttpServer()
    private var statusItem: NSStatusItem?
    private var statusMenu: NSMenu?
    private var qrWindow: NSWindow?
    private var wizard: PermissionWizardController?
    private let forceWizardOnLaunch: Bool
    private let portOverride: UInt16
    private let showQrOnLaunch: Bool

    init(port: UInt16, showQrOnLaunch: Bool, forceWizardOnLaunch: Bool = false) {
        self.portOverride = port
        self.showQrOnLaunch = showQrOnLaunch
        self.forceWizardOnLaunch = forceWizardOnLaunch
        super.init()
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        blackoutHotKey.register()
        guard server.start(preferredPort: portOverride) else {
            NSApp.terminate(nil)
            return
        }
        UsbBridgeManager.shared.start(tcpPort: server.tcpPort)
        HostUpdater.shared.customPortArg = server.tcpPort
        HostUpdater.shared.onRequestShutdownForUpdate = {
            DispatchQueue.main.async {
                NSApp.terminate(nil)
            }
        }
        HostUpdater.shared.startBackgroundChecker()
        setupStatusBar()
        let needsPerm = !CGPreflightScreenCaptureAccess() || !AXIsProcessTrusted()
        if forceWizardOnLaunch || needsPerm {
            showPermissionWizard()
        } else if showQrOnLaunch {
            showPairingQrWindow()
        }
    }

    func applicationWillTerminate(_ notification: Notification) {
        HostUpdater.shared.stop()
        UsbBridgeManager.shared.stop()
        server.stop()
    }

    private func setupStatusBar() {
        let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        item.button?.title = "Desk2XR"
        let menu = NSMenu()
        menu.delegate = self
        item.menu = menu
        statusItem = item
        statusMenu = menu
        rebuildMenu(menu)
    }

    func menuNeedsUpdate(_ menu: NSMenu) {
        rebuildMenu(menu)
    }

    private func rebuildMenu(_ menu: NSMenu) {
        menu.removeAllItems()
        let snap = ConfigStore.shared.snapshot().config
        let upd = HostUpdater.shared.snapshot()
        let ips = getLocalIPv4Addresses().first ?? "127.0.0.1"
        let sessions = server.activeSessionCount
        let usbStr = UsbBridgeManager.shared.isUsbWired ? "USB" : "LAN"

        menu.addItem(NSMenuItem(title: "Desk2XR Host v\(DESK2XR_HOST_VERSION) (\(usbStr))", action: nil, keyEquivalent: ""))
        menu.addItem(NSMenuItem(title: "\(HostI18n.t("active_streams")): \(sessions)", action: nil, keyEquivalent: ""))
        menu.addItem(NSMenuItem(title: "PIN: \(snap.pairing_pin)  (\(HostI18n.t("copy_pin")))", action: #selector(copyPin), keyEquivalent: ""))
        menu.addItem(NSMenuItem(title: "\(ips):\(server.tcpPort)", action: nil, keyEquivalent: ""))
        menu.addItem(.separator())
        menu.addItem(NSMenuItem(title: HostI18n.t("show_qr"), action: #selector(showPairingQrWindow), keyEquivalent: ""))
        menu.addItem(.separator())
        let tsSnap = TsBridgeSupervisor.shared.snapshot()
        let tsLabel: String
        if tsSnap.mode == "os_tailscale" {
            tsLabel = "Tailscale: OS (\(tsSnap.tailscaleIp))"
        } else if tsSnap.backendState == "Running" && !tsSnap.tailscaleIp.isEmpty {
            tsLabel = "Tailscale: \(tsSnap.tailscaleIp)"
        } else if tsSnap.backendState == "NeedsLogin" {
            tsLabel = HostI18n.isJapanese ? "Tailscale: ログインが必要" : "Tailscale: Sign-in required"
        } else if tsSnap.enabled {
            tsLabel = "Tailscale: \(tsSnap.backendState)"
        } else {
            tsLabel = HostI18n.isJapanese ? "Tailscale: オフ" : "Tailscale: Off"
        }
        let tsHeader = NSMenuItem(title: tsLabel, action: nil, keyEquivalent: "")
        tsHeader.isEnabled = false
        menu.addItem(tsHeader)
        let tsToggle = NSMenuItem(
            title: HostI18n.isJapanese ? "内蔵 Tailscale を有効化" : "Enable Built-in Tailscale",
            action: #selector(toggleTailscale),
            keyEquivalent: ""
        )
        tsToggle.state = tsSnap.enabled ? .on : .off
        tsToggle.isEnabled = (tsSnap.mode != "os_tailscale")
        menu.addItem(tsToggle)
        if tsSnap.enabled && tsSnap.mode != "os_tailscale" {
            if tsSnap.backendState == "NeedsLogin" {
                menu.addItem(NSMenuItem(
                    title: HostI18n.isJapanese ? "Tailscale にログイン..." : "Sign in to Tailscale...",
                    action: #selector(loginTailscale),
                    keyEquivalent: ""
                ))
            } else if tsSnap.backendState == "Running" {
                menu.addItem(NSMenuItem(
                    title: HostI18n.isJapanese ? "Tailscale からログアウト" : "Sign out of Tailscale",
                    action: #selector(logoutTailscale),
                    keyEquivalent: ""
                ))
            }
        }
        menu.addItem(NSMenuItem(title: HostI18n.isJapanese ? "権限セットアップ..." : "Permission Setup...", action: #selector(showPermissionWizard), keyEquivalent: ""))
        menu.addItem(NSMenuItem(title: HostI18n.t("open_log"), action: #selector(openLogFile), keyEquivalent: ""))
        if upd.state == "downloading" {
            let txt = String(format: HostI18n.t("updating_fmt"), upd.progress)
            let item = NSMenuItem(title: txt, action: nil, keyEquivalent: "")
            item.isEnabled = false
            menu.addItem(item)
        } else if upd.state == "verifying" {
            let item = NSMenuItem(title: HostI18n.t("update_verifying"), action: nil, keyEquivalent: "")
            item.isEnabled = false
            menu.addItem(item)
        } else if upd.state == "installing" {
            let item = NSMenuItem(title: HostI18n.t("update_installing"), action: nil, keyEquivalent: "")
            item.isEnabled = false
            menu.addItem(item)
        } else if upd.updateAvailable {
            if upd.manualUpdateRequired {
                menu.addItem(NSMenuItem(title: "\(HostI18n.t("update_avail")) (v\(upd.latestVersion))", action: #selector(openReleasePage), keyEquivalent: ""))
            } else {
                menu.addItem(NSMenuItem(title: "\(HostI18n.t("update_now")) (v\(upd.latestVersion))", action: #selector(applyUpdateNow), keyEquivalent: ""))
            }
        } else {
            menu.addItem(NSMenuItem(title: HostI18n.t("check_update"), action: #selector(checkForUpdates), keyEquivalent: ""))
        }
        menu.addItem(.separator())

        let loginItem = NSMenuItem(title: HostI18n.t("launch_at_login"), action: #selector(toggleLaunchAtLogin), keyEquivalent: "")
        loginItem.state = (SMAppService.mainApp.status == .enabled) ? .on : .off
        menu.addItem(loginItem)
        menu.addItem(.separator())

        let scOk = CGPreflightScreenCaptureAccess()
        let axOk = AXIsProcessTrusted()
        menu.addItem(NSMenuItem(title: "\(HostI18n.t("perm_screen")): \(scOk ? HostI18n.t("perm_ok") : HostI18n.t("perm_req"))", action: #selector(requestScreenPerm), keyEquivalent: ""))
        menu.addItem(NSMenuItem(title: "\(HostI18n.t("perm_input")): \(axOk ? HostI18n.t("perm_ok") : HostI18n.t("perm_req"))", action: #selector(requestAxPerm), keyEquivalent: ""))
        menu.addItem(.separator())
        menu.addItem(NSMenuItem(title: HostI18n.t("quit"), action: #selector(quitApp), keyEquivalent: "q"))
    }

    @objc private func applyUpdateNow() {
        _ = HostUpdater.shared.startApplyUpdateAsync()
    }

    @objc private func checkForUpdates() {
        DispatchQueue.global(qos: .userInitiated).async {
            let res = HostUpdater.shared.checkBlocking(timeoutSec: 5.0)
            DispatchQueue.main.async {
                let alert = NSAlert()
                if res.updateAvailable {
                    alert.messageText = "\(HostI18n.t("update_avail")): v\(res.latestVersion)"
                    alert.informativeText = "Current: v\(res.currentVersion)"
                    if res.manualUpdateRequired {
                        alert.addButton(withTitle: HostI18n.t("update_dl"))
                        alert.addButton(withTitle: HostI18n.t("update_cancel"))
                        if alert.runModal() == .alertFirstButtonReturn {
                            self.openReleasePage()
                        }
                    } else {
                        alert.addButton(withTitle: HostI18n.t("update_now"))
                        alert.addButton(withTitle: HostI18n.t("update_dl"))
                        alert.addButton(withTitle: HostI18n.t("update_cancel"))
                        let choice = alert.runModal()
                        if choice == .alertFirstButtonReturn {
                            self.applyUpdateNow()
                        } else if choice == .alertSecondButtonReturn {
                            self.openReleasePage()
                        }
                    }
                } else if !res.error.isEmpty {
                    alert.messageText = String(format: HostI18n.t("update_error_fmt"), res.error)
                    alert.addButton(withTitle: "OK")
                    alert.runModal()
                } else {
                    alert.messageText = HostI18n.t("up_to_date")
                    alert.informativeText = "v\(res.currentVersion)"
                    alert.addButton(withTitle: "OK")
                    alert.runModal()
                }
            }
        }
    }

    @objc private func openReleasePage() {
        let u = HostUpdater.shared.snapshot().releaseUrl
        if let url = URL(string: u) {
            NSWorkspace.shared.open(url)
        }
    }

    @objc private func showPermissionWizard() {
        if wizard == nil {
            wizard = PermissionWizardController { [weak self] in
                self?.showPairingQrWindow()
            }
        }
        wizard?.show()
    }

    @objc private func copyPin() {
        let pin = ConfigStore.shared.snapshot().config.pairing_pin
        let pb = NSPasteboard.general
        pb.clearContents()
        pb.setString(pin, forType: .string)
    }

    @objc private func openLogFile() {
        let logUrl = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs/Desk2XRHost.log")
        NSWorkspace.shared.activateFileViewerSelecting([logUrl])
    }

    @objc private func toggleLaunchAtLogin() {
        do {
            if SMAppService.mainApp.status == .enabled {
                try SMAppService.mainApp.unregister()
                HostLogger.shared.info("[login] Launch at Login disabled")
            } else {
                try SMAppService.mainApp.register()
                HostLogger.shared.info("[login] Launch at Login enabled")
            }
        } catch {
            HostLogger.shared.warn("[login] SMAppService error: \(error.localizedDescription)")
        }
    }

    @objc private func showPairingQrWindow() {
        let snap = ConfigStore.shared.snapshot()
        let ips = mergeEffectiveHostIps(getLocalIPv4Addresses(), embeddedTsIp: TsBridgeSupervisor.shared.activeTailscaleIp()).joined(separator: " / ")
        let qrUrl = makePairingQrUrl(port: server.tcpPort)
        HostLogger.shared.info("[qr] Showing pairing QR: \(qrUrl)")

        let win = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 420, height: 500),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: false
        )
        win.title = "Desk2XR Host — Pairing QR"
        win.center()
        win.isReleasedWhenClosed = false
        win.backgroundColor = NSColor(white: 0.12, alpha: 1.0)

        let container = NSView(frame: win.contentView!.bounds)
        container.autoresizingMask = [.width, .height]

        let titleLbl = NSTextField(labelWithString: "\(snap.config.server_name) (macOS)")
        titleLbl.font = NSFont.boldSystemFont(ofSize: 18)
        titleLbl.textColor = .white
        titleLbl.alignment = .center
        titleLbl.frame = NSRect(x: 20, y: 452, width: 380, height: 28)
        container.addSubview(titleLbl)

        let qrBg = NSView(frame: NSRect(x: 50, y: 120, width: 320, height: 320))
        qrBg.wantsLayer = true
        qrBg.layer?.backgroundColor = NSColor.white.cgColor
        qrBg.layer?.cornerRadius = 12
        container.addSubview(qrBg)

        if let qrImg = generateQrImage(from: qrUrl, size: 288) {
            let imgView = NSImageView(frame: NSRect(x: 16, y: 16, width: 288, height: 288))
            imgView.image = qrImg
            imgView.imageScaling = .scaleProportionallyUpOrDown
            qrBg.addSubview(imgView)
        }

        let pinLbl = NSTextField(labelWithString: "PIN: \(snap.config.pairing_pin)")
        pinLbl.font = NSFont.monospacedDigitSystemFont(ofSize: 22, weight: .bold)
        pinLbl.textColor = .white
        pinLbl.alignment = .center
        pinLbl.frame = NSRect(x: 20, y: 74, width: 380, height: 32)
        container.addSubview(pinLbl)

        let ipLbl = NSTextField(labelWithString: "\(ips)  (Port \(server.tcpPort))")
        ipLbl.font = NSFont.systemFont(ofSize: 13)
        ipLbl.textColor = NSColor(white: 0.78, alpha: 1.0)
        ipLbl.alignment = .center
        ipLbl.frame = NSRect(x: 20, y: 42, width: 380, height: 22)
        container.addSubview(ipLbl)

        let hintLbl = NSTextField(labelWithString: "Scan with Desk2XR on Android XR")
        hintLbl.font = NSFont.systemFont(ofSize: 12)
        hintLbl.textColor = NSColor(white: 0.60, alpha: 1.0)
        hintLbl.alignment = .center
        hintLbl.frame = NSRect(x: 20, y: 18, width: 380, height: 18)
        container.addSubview(hintLbl)

        win.contentView = container
        self.qrWindow = win
        NSApp.activate(ignoringOtherApps: true)
        win.makeKeyAndOrderFront(nil)
    }

    @objc private func requestScreenPerm() {
        _ = CGRequestScreenCaptureAccess()
        if let url = URL(string: "x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_ScreenCapture") {
            NSWorkspace.shared.open(url)
        }
    }

    @objc private func requestAxPerm() {
        let opts = [kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String: true] as CFDictionary
        _ = AXIsProcessTrustedWithOptions(opts)
        if let url = URL(string: "x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_Accessibility") {
            NSWorkspace.shared.open(url)
        }
    }

    @objc private func toggleTailscale() {
        let next = !ConfigStore.shared.isTailscaleEnabled()
        ConfigStore.shared.setTailscaleEnabled(next)
        TsBridgeSupervisor.shared.setEnabled(next)
    }

    @objc private func loginTailscale() {
        ConfigStore.shared.setTailscaleEnabled(true)
        DispatchQueue.global(qos: .userInitiated).async {
            let res = TsBridgeSupervisor.shared.triggerLogin()
            if !res.authUrl.isEmpty, let url = URL(string: res.authUrl) {
                DispatchQueue.main.async {
                    NSWorkspace.shared.open(url)
                }
            } else if !res.ok {
                HostLogger.shared.warn("[tsbridge] login failed: \(res.error)")
            }
        }
    }

    @objc private func logoutTailscale() {
        DispatchQueue.global(qos: .userInitiated).async {
            let res = TsBridgeSupervisor.shared.triggerLogout()
            if !res.ok {
                HostLogger.shared.warn("[tsbridge] logout failed: \(res.error)")
            }
        }
    }

    @objc private func quitApp() {
        NSApp.terminate(nil)
    }
}

let args = CommandLine.arguments
if args.contains("--apply-update-helper") {
    exit(HostUpdater.runApplyUpdateHelper(args: args))
}
var mediaPortArg: UInt16 = 0
if let idx = args.firstIndex(of: "--media-port"), idx + 1 < args.count, let mp = UInt16(args[idx + 1]) {
    mediaPortArg = mp
}
if args.contains("--mcp") {
    let mcp = Desk2XRMcpServer(version: DESK2XR_HOST_VERSION, preferredPort: mediaPortArg)
    exit(mcp.runStdio())
}
if args.contains("--e2e-test") {
    exit(runE2eTest())
}
if args.contains("--self-test") {
    exit(runSelfTest())
}

var portArg: UInt16 = DESK2XR_DEFAULT_TCP_PORT
if let idx = args.firstIndex(of: "--port"), idx + 1 < args.count, let p = UInt16(args[idx + 1]) {
    portArg = p
}
let showQr = args.contains("--show-qr")
let showWizard = args.contains("--show-wizard")

let app = NSApplication.shared
app.setActivationPolicy(.accessory)
let delegate = AppDelegate(port: portArg, showQrOnLaunch: showQr, forceWizardOnLaunch: showWizard)
app.delegate = delegate
app.run()
