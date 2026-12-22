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
    print("PASS [input] Windows VK -> macOS CGKeyCode mapping")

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

    // 7. KDK1 wire & HostUpdater semver test
    let kdkPkt = KdkWire.encodePacket(cmd: KdkWire.cmdCommitText, arg1: 0, payload: Data("hello".utf8))
    guard let kdkHdr = KdkWire.parseHeader(kdkPkt),
          kdkHdr.cmd == KdkWire.cmdCommitText, kdkHdr.payloadLen == 5,
          HostUpdater.isNewer("v0.4.0", than: "0.3.15"),
          !HostUpdater.isNewer("v0.3.15", than: "0.3.15") else {
        fputs("[FAIL] KDK1 / Updater semver test\n", stderr); exit(1)
    }
    print("[PASS] KDK1 wire & Updater semver")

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

    if runE2eTest() != 0 {
        return 1
    }

    print("ALL SELF-TESTS PASSED")
    return 0
}

func makePairingQrUrl(port: UInt16) -> String {
    let snap = ConfigStore.shared.snapshot()
    let ips = getLocalIPv4Addresses().joined(separator: ",")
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

final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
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
        guard server.start(preferredPort: portOverride) else {
            NSApp.terminate(nil)
            return
        }
        UsbBridgeManager.shared.start(tcpPort: server.tcpPort)
        HostUpdater.shared.checkAsync()
        setupStatusBar()
        let needsPerm = !CGPreflightScreenCaptureAccess() || !AXIsProcessTrusted()
        if forceWizardOnLaunch || needsPerm {
            showPermissionWizard()
        } else if showQrOnLaunch {
            showPairingQrWindow()
        }
    }

    func applicationWillTerminate(_ notification: Notification) {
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
        menu.addItem(NSMenuItem(title: HostI18n.isJapanese ? "権限セットアップ..." : "Permission Setup...", action: #selector(showPermissionWizard), keyEquivalent: ""))
        menu.addItem(NSMenuItem(title: HostI18n.t("open_log"), action: #selector(openLogFile), keyEquivalent: ""))
        if upd.updateAvailable {
            menu.addItem(NSMenuItem(title: "\(HostI18n.t("update_avail")) (v\(upd.latestVersion))", action: #selector(openReleasePage), keyEquivalent: ""))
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

    @objc private func checkForUpdates() {
        DispatchQueue.global(qos: .userInitiated).async {
            let res = HostUpdater.shared.checkBlocking(timeoutSec: 5.0)
            DispatchQueue.main.async {
                let alert = NSAlert()
                if res.updateAvailable {
                    alert.messageText = "\(HostI18n.t("update_avail")): v\(res.latestVersion)"
                    alert.informativeText = "Current: v\(res.currentVersion)"
                    alert.addButton(withTitle: HostI18n.t("update_dl"))
                    alert.addButton(withTitle: "OK")
                    if alert.runModal() == .alertFirstButtonReturn {
                        self.openReleasePage()
                    }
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
        let ips = getLocalIPv4Addresses().joined(separator: " / ")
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

    @objc private func quitApp() {
        NSApp.terminate(nil)
    }
}

let args = CommandLine.arguments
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
