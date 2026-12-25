import Foundation
import Darwin
import CoreGraphics
import ApplicationServices

final class Desk2XRHttpServer: @unchecked Sendable {
    private(set) var tcpPort: UInt16 = DESK2XR_DEFAULT_TCP_PORT
    private let udpPort: UInt16 = DESK2XR_DEFAULT_UDP_PORT
    private var listenFd: Int32 = -1
    private var running = false
    private var discovery: DiscoveryService?
    private let sessionsLock = NSLock()
    private var activeStopClosures: [UUID: () -> Void] = [:]

    var activeSessionCount: Int {
        sessionsLock.lock()
        defer { sessionsLock.unlock() }
        return activeStopClosures.count
    }

    func start(preferredPort: UInt16 = DESK2XR_DEFAULT_TCP_PORT, bindLoopbackOnly: Bool = false) -> Bool {
        signal(SIGPIPE, SIG_IGN)
        let candidatePorts: [UInt16] = (preferredPort == 0) ? [0] : [preferredPort, 49154, 49155, 49156, 49157, 49158, 49159, 49160]
        var boundFd: Int32 = -1
        for port in candidatePorts {
            let fd = Darwin.socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)
            guard fd >= 0 else { continue }
            var yes: Int32 = 1
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, socklen_t(MemoryLayout<Int32>.size))
            var addr = sockaddr_in()
            addr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
            addr.sin_family = sa_family_t(AF_INET)
            addr.sin_addr.s_addr = bindLoopbackOnly ? inet_addr("127.0.0.1") : INADDR_ANY.bigEndian
            addr.sin_port = port.bigEndian
            let rc = withUnsafePointer(to: &addr) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    Darwin.bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
                }
            }
            if rc == 0 && Darwin.listen(fd, 32) == 0 {
                boundFd = fd
                if port == 0 {
                    var actual = sockaddr_in()
                    var alen = socklen_t(MemoryLayout<sockaddr_in>.size)
                    _ = withUnsafeMutablePointer(to: &actual) { ptr in
                        ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                            Darwin.getsockname(fd, $0, &alen)
                        }
                    }
                    tcpPort = UInt16(bigEndian: actual.sin_port)
                } else {
                    tcpPort = port
                }
                break
            }
            Darwin.close(fd)
        }

        guard boundFd >= 0 else {
            HostLogger.shared.err("[server] Failed to bind any TCP port")
            return false
        }
        listenFd = boundFd
        running = true

        let disc = DiscoveryService(tcpPort: tcpPort, udpPort: udpPort)
        if !bindLoopbackOnly {
            disc.start()
            ClipboardSyncManager.shared.start()
            _ = XrMediaHubMac.shared.startMediaHttpServer()
        }
        discovery = disc

        let snap = ConfigStore.shared.snapshot()
        let addrs = getLocalIPv4Addresses()
        HostLogger.shared.info("[server] Desk2XR macOS Host v\(DESK2XR_HOST_VERSION) listening TCP \(tcpPort) / UDP \(udpPort)")
        HostLogger.shared.info("[server] Name=\"\(snap.config.server_name)\" | PIN=\(snap.config.pairing_pin) | IPs=\(addrs.joined(separator: ", "))")
        HostLogger.shared.info("[server] Permissions: ScreenCapture=\(CGPreflightScreenCaptureAccess()) Accessibility=\(AXIsProcessTrusted())")

        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            self?.acceptLoop()
        }
        return true
    }

    func registerTestTarget(_ target: UdpSessionTarget) {
        discovery?.registerUdpTarget(target)
    }

    func unregisterTestTarget(key: UInt64) {
        discovery?.unregisterUdpTarget(key: key)
    }

    func stop() {
        running = false
        if listenFd >= 0 {
            Darwin.close(listenFd)
            listenFd = -1
        }
        discovery?.stop()
        discovery = nil
        ClipboardSyncManager.shared.stop()
        XrMediaHubMac.shared.stopMediaHttpServer()
        stopAllStreams()
        DisplayManager.shared.restoreOnExit()
    }

    private func stopAllStreams() {
        sessionsLock.lock()
        let stops = Array(activeStopClosures.values)
        activeStopClosures.removeAll()
        sessionsLock.unlock()
        for fn in stops { fn() }
    }

    private func acceptLoop() {
        while running {
            var clientAddr = sockaddr_in()
            var addrLen = socklen_t(MemoryLayout<sockaddr_in>.size)
            let clientFd = withUnsafeMutablePointer(to: &clientAddr) { ptr in
                ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sa in
                    Darwin.accept(listenFd, sa, &addrLen)
                }
            }
            if clientFd < 0 {
                if !running { break }
                continue
            }
            var ipBuf = [CChar](repeating: 0, count: Int(INET_ADDRSTRLEN))
            var sinAddr = clientAddr.sin_addr
            inet_ntop(AF_INET, &sinAddr, &ipBuf, socklen_t(INET_ADDRSTRLEN))
            let clientIp = String(cString: ipBuf)

            var yes: Int32 = 1
            setsockopt(clientFd, IPPROTO_TCP, TCP_NODELAY, &yes, socklen_t(MemoryLayout<Int32>.size))
            setsockopt(clientFd, SOL_SOCKET, SO_NOSIGPIPE, &yes, socklen_t(MemoryLayout<Int32>.size))

            DispatchQueue.global(qos: .userInteractive).async { [weak self] in
                self?.handleClient(fd: clientFd, clientIp: clientIp)
            }
        }
    }

    private func handleClient(fd: Int32, clientIp: String) {
        defer { Darwin.close(fd) }

        guard let (headerBlock, initialBody) = readHttpHeaders(fd: fd) else { return }
        let lines = headerBlock.components(separatedBy: "\r\n")
        guard let reqLine = lines.first else { return }
        let parts = reqLine.split(separator: " ")
        guard parts.count >= 2 else { return }
        let method = String(parts[0])
        let target = String(parts[1])
        let path = target.split(separator: "?", maxSplits: 1).first.map(String.init) ?? target

        var headers: [String: String] = [:]
        for line in lines.dropFirst() {
            if let colon = line.firstIndex(of: ":") {
                let k = line[..<colon].trimmingCharacters(in: .whitespaces).lowercased()
                let v = line[line.index(after: colon)...].trimmingCharacters(in: .whitespaces)
                headers[k] = v
            }
        }
        let contentLen = Int(headers["content-length"] ?? "0") ?? 0

        if method == "GET" && path == "/api/info" {
            let cfg = ConfigStore.shared.snapshot().config
            let addrs = getLocalIPv4Addresses()
            let recCodec = VideoStreamPipeline.supportsHevcMain10 ? "hevc10" : "hevc"
            let json = "{\"id\":\"\(jsonEscape(cfg.host_id))\"," +
                       "\"name\":\"\(jsonEscape(cfg.server_name))\"," +
                       "\"version\":\"\(DESK2XR_HOST_VERSION)\"," +
                       "\"update_available\":false,\"manual_update_required\":false," +
                       "\"latest_version\":\"\(DESK2XR_HOST_VERSION)\"," +
                       "\"state\":\"idle\",\"progress\":0,\"error\":\"\"," +
                       "\"host_arch\":\"arm64\"," +
                       "\"port\":\(tcpPort)," +
                       "\"recommended_codec\":\"\(recCodec)\"," +
                       "\"usb_wired\":\(clientIp == "127.0.0.1" ? "true" : "false")," +
                       "\"addresses\":\(ipv4ListToJson(addrs))," +
                       "\"requires_pair\":true}"
            sendHttpJson(fd: fd, status: 200, reason: "OK", json: json)
            return
        }

        if method == "POST" && path == "/api/pair" {
            let bodyData = readRemainingBody(fd: fd, initial: initialBody, totalLen: min(contentLen, 4096))
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let pin = (obj["pin"] as? String) ?? ""
            let otk = (obj["otk"] as? String) ?? ""
            let devName = (obj["device_name"] as? String) ?? "Android XR"

            switch ConfigStore.shared.attemptPair(pin: pin, otk: otk) {
            case .lockedOut:
                sendHttpJson(fd: fd, status: 429, reason: "Too Many Requests", json: "{\"ok\":false,\"error\":\"too_many_attempts\"}")
            case .invalidPin:
                HostLogger.shared.warn("[pair] from=\(clientIp) device=\"\(devName)\" -> REJECTED invalid_pin")
                sendHttpJson(fd: fd, status: 403, reason: "Forbidden", json: "{\"ok\":false,\"error\":\"invalid_pin\"}")
            case .success(let token, let hostId, let name):
                let addrs = getLocalIPv4Addresses()
                let recCodec = VideoStreamPipeline.supportsHevcMain10 ? "hevc10" : "hevc"
                HostLogger.shared.info("[pair] from=\(clientIp) device=\"\(devName)\" -> SUCCESS")
                let json = "{\"ok\":true," +
                           "\"token\":\"\(jsonEscape(token))\"," +
                           "\"id\":\"\(jsonEscape(hostId))\"," +
                           "\"name\":\"\(jsonEscape(name))\"," +
                           "\"usb_wired\":\(clientIp == "127.0.0.1" ? "true" : "false")," +
                           "\"vdd_available\":\(DisplayManager.shared.isVddAvailable ? "true" : "false")," +
                           "\"recommended_codec\":\"\(recCodec)\"," +
                           "\"addresses\":\(ipv4ListToJson(addrs))}"
                sendHttpJson(fd: fd, status: 200, reason: "OK", json: json)
            }
            return
        }

        let token = extractToken(headers: headers, target: target)
        guard ConfigStore.shared.isAuthorized(token: token) else {
            HostLogger.shared.warn("[http] 401 \(method) \(path) from=\(clientIp)")
            sendHttpJson(fd: fd, status: 401, reason: "Unauthorized", json: "{\"ok\":false,\"error\":\"unauthorized\"}")
            return
        }

        let maxBody = (path == "/api/clipboard/files") ? (256 * 1024 * 1024) : ((path == "/api/clipboard") ? (24 * 1024 * 1024) : 65536)
        let bodyData = contentLen > 0 ? readRemainingBody(fd: fd, initial: initialBody, totalLen: min(contentLen, maxBody)) : Data()

        if method == "GET" && path == "/api/ping" {
            let clip = ClipboardSyncManager.shared.snapshot()
            let upd = HostUpdater.shared.snapshot()
            let json = "{\"ok\":true,\"ar_only_mode\":\(DisplayManager.shared.isArOnlyMode ? "true" : "false"),\"physical_blackout\":\(DisplayManager.shared.isBlackoutEnabled ? "true" : "false")," +
                       upd.toJsonFields() + "," +
                       "\"clip_seq\":\(clip.seq),\"clip_kind\":\"\(jsonEscape(clip.kind))\"," +
                       "\"clip_hash\":\"\(jsonEscape(clip.hash))\",\"clip_files_bytes\":\(clip.filesBytes),\"clip_files_count\":\(clip.filesCount)}"
            sendHttpJson(fd: fd, status: 200, reason: "OK", json: json)
            return
        }

        if method == "POST" && path == "/api/host/update/check" {
            let upd = HostUpdater.shared.checkBlocking(timeoutSec: 4.5)
            sendHttpJson(fd: fd, status: 200, reason: "OK", json: "{\"ok\":true," + upd.toJsonFields() + "}")
            return
        }

        if method == "GET" && path == "/api/host/logs" {
            let maxLines = max(10, min(1000, Int(queryParam(target, "lines")) ?? 200))
            let logUrl = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs/Desk2XRHost.log")
            let rawText = (try? String(contentsOf: logUrl, encoding: .utf8)) ?? "(empty)"
            let tailLines = rawText.split(separator: "\n", omittingEmptySubsequences: false).suffix(maxLines).joined(separator: "\n")
            var redacted = "=== Desk2XRHost.log ===\n" + tailLines + "\n"
            let snap = ConfigStore.shared.snapshot()
            for sec in ([snap.config.pairing_pin, snap.otk] + snap.config.paired_tokens) where sec.count >= 4 {
                redacted = redacted.replacingOccurrences(of: sec, with: "[REDACTED]")
            }
            let outData = Data(redacted.utf8)
            let hdr = "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: \(outData.count)\r\nConnection: close\r\n\r\n"
            _ = sendAll(fd: fd, data: Data(hdr.utf8))
            _ = sendAll(fd: fd, data: outData)
            return
        }

        if method == "GET" && path == "/api/clipboard/files" {
            if let b = ClipboardSyncManager.shared.readCurrentFilesBundle() {
                let hdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-files\r\nX-Desk2XR-Clip-Hash: \(b.hash)\r\nContent-Length: \(b.data.count)\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
                _ = sendAll(fd: fd, data: Data(hdr.utf8))
                _ = sendAll(fd: fd, data: b.data)
            } else {
                let hdr = "HTTP/1.1 204 No Content\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
                _ = sendAll(fd: fd, data: Data(hdr.utf8))
            }
            return
        }

        if method == "POST" && path == "/api/clipboard/files" {
            let doPaste = (queryParam(target, "paste") == "1")
            let ok = ClipboardSyncManager.shared.writeFilesBundle(bodyData, doPaste: doPaste)
            sendHttpJson(fd: fd, status: ok ? 200 : 400, reason: ok ? "OK" : "Bad Request", json: "{\"ok\":\(ok ? "true" : "false")}")
            return
        }

        if method == "GET" && path == "/api/sources" {
            sendHttpJson(fd: fd, status: 200, reason: "OK", json: DisplayManager.shared.sourcesJson())
            return
        }

        if method == "GET" && path == "/api/window/icon" {
            let id = queryParam(target, "id")
            let sz = Int(queryParam(target, "size")) ?? 64
            if let png = DisplayManager.shared.captureWindowIconPng(id: id, sizePx: sz), !png.isEmpty {
                let hdr = "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: \(png.count)\r\nConnection: close\r\n\r\n"
                _ = sendAll(fd: fd, data: Data(hdr.utf8))
                _ = sendAll(fd: fd, data: png)
            } else {
                sendHttpJson(fd: fd, status: 404, reason: "Not Found", json: "{\"ok\":false,\"error\":\"icon_unavailable\"}")
            }
            return
        }

        if method == "POST" && path == "/api/window/resize" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let id = (obj["id"] as? String) ?? ""
            let w = (obj["width"] as? Int) ?? 0
            let h = (obj["height"] as? Int) ?? 0
            let res = DisplayManager.shared.resizeWindow(id: id, width: w, height: h)
            if res.ok {
                sendHttpJson(fd: fd, status: 200, reason: "OK", json: "{\"ok\":true,\"applied_width\":\(res.appliedW),\"applied_height\":\(res.appliedH),\"changed\":\(res.changed ? "true" : "false"),\"resizable\":\(res.resizable ? "true" : "false")}")
            } else {
                sendHttpJson(fd: fd, status: 404, reason: "Not Found", json: "{\"ok\":false,\"error\":\"\(res.error)\"}")
            }
            return
        }

        if method == "GET" && path == "/api/display/state" {
            sendHttpJson(fd: fd, status: 200, reason: "OK", json: DisplayManager.shared.stateJson())
            return
        }

        if method == "GET" && path == "/api/thumbnail" {
            let srcType = queryParam(target, "type")
            let id = queryParam(target, "id")
            let reqW = Int(queryParam(target, "w")) ?? 320
            let sem = DispatchSemaphore(value: 0)
            var jpegData: Data?
            if srcType == "window" {
                guard let win = DisplayManager.shared.resolveWindow(id: id) else {
                    sendHttpJson(fd: fd, status: 404, reason: "Not Found", json: "{\"ok\":false,\"error\":\"not_found\"}")
                    return
                }
                Task {
                    jpegData = await DisplayManager.shared.captureWindowThumbnailJpeg(windowID: win.windowID, maxW: reqW)
                    sem.signal()
                }
            } else {
                guard let mon = DisplayManager.shared.resolveDisplay(id: id) else {
                    sendHttpJson(fd: fd, status: 404, reason: "Not Found", json: "{\"ok\":false,\"error\":\"not_found\"}")
                    return
                }
                Task {
                    jpegData = await DisplayManager.shared.captureThumbnailJpeg(displayID: mon.displayID, maxW: reqW)
                    sem.signal()
                }
            }
            _ = sem.wait(timeout: .now() + 2.0)
            if let jpg = jpegData, !jpg.isEmpty {
                let hdr = "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: \(jpg.count)\r\nConnection: close\r\n\r\n"
                _ = sendAll(fd: fd, data: Data(hdr.utf8))
                _ = sendAll(fd: fd, data: jpg)
            } else {
                sendHttpJson(fd: fd, status: 404, reason: "Not Found", json: "{\"ok\":false,\"error\":\"thumbnail_unavailable\"}")
            }
            return
        }

        if method == "POST" && path == "/api/display/mode" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let arOnly = (obj["ar_only"] as? Bool) ?? false
            let virtCount = (obj["virtual_count"] as? Int) ?? 1
            let w = (obj["width"] as? Int) ?? 0
            let h = (obj["height"] as? Int) ?? 0
            let hz = (obj["hz"] as? Int) ?? (obj["refresh_hz"] as? Int) ?? 0
            let dpi = (obj["dpi"] as? Int) ?? 0
            let res = DisplayManager.shared.setArOnlyMode(arOnly, virtualCount: virtCount, width: w, height: h, hz: hz, dpi: dpi)
            if res.ok {
                sendHttpJson(fd: fd, status: 200, reason: "OK", json: DisplayManager.shared.stateJson())
            } else {
                sendHttpJson(fd: fd, status: 500, reason: "Internal Server Error", json: "{\"ok\":false,\"error\":\"\(jsonEscape(res.error ?? "mode_failed"))\"}")
            }
            return
        }

        if method == "POST" && path == "/api/system/lock" {
            let ok = DisplayManager.shared.lockWorkstation()
            sendHttpJson(fd: fd, status: 200, reason: "OK", json: ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"lock_failed\"}")
            return
        }

        if method == "POST" && path == "/api/display/blackout" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let enabled = (obj["enabled"] as? Bool) ?? true
            let res = DisplayManager.shared.setBlackout(enabled)
            if res.ok {
                sendHttpJson(fd: fd, status: 200, reason: "OK", json: DisplayManager.shared.stateJson())
            } else {
                let st = (res.error == "no_physical_monitors") ? 400 : 500
                sendHttpJson(fd: fd, status: st, reason: st == 400 ? "Bad Request" : "Internal Server Error", json: "{\"ok\":false,\"error\":\"\(jsonEscape(res.error ?? "blackout_failed"))\"}")
            }
            return
        }

        if method == "POST" && path == "/api/display/add_virtual" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let w = (obj["width"] as? Int) ?? 2560
            let h = (obj["height"] as? Int) ?? 1600
            let hz = (obj["hz"] as? Int) ?? (obj["refresh_hz"] as? Int) ?? 72
            let dpi = (obj["dpi"] as? Int) ?? 150
            let res = DisplayManager.shared.addVirtualMonitor(width: w, height: h, hz: hz, dpi: dpi)
            if let addedId = res.id {
                sendHttpJson(fd: fd, status: 200, reason: "OK", json: "{\"ok\":true,\"id\":\"\(jsonEscape(addedId))\"}")
            } else {
                sendHttpJson(fd: fd, status: 400, reason: "Bad Request", json: "{\"ok\":false,\"error\":\"\(jsonEscape(res.error ?? "failed"))\"}")
            }
            return
        }

        if method == "POST" && path == "/api/display/remove_virtual" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let id = obj["id"] as? String
            let ok = DisplayManager.shared.removeVirtualMonitor(id: id)
            sendHttpJson(fd: fd, status: ok ? 200 : 400, reason: ok ? "OK" : "Bad Request", json: "{\"ok\":\(ok ? "true" : "false")}")
            return
        }

        if method == "POST" && path == "/api/display/virtual_count" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let cnt = (obj["count"] as? Int) ?? 0
            let w = (obj["width"] as? Int) ?? 2560
            let h = (obj["height"] as? Int) ?? 1600
            let hz = (obj["hz"] as? Int) ?? (obj["refresh_hz"] as? Int) ?? 72
            let dpi = (obj["dpi"] as? Int) ?? 150
            DisplayManager.shared.setVirtualCount(cnt, width: w, height: h, hz: hz, dpi: dpi)
            sendHttpJson(fd: fd, status: 200, reason: "OK", json: DisplayManager.shared.stateJson())
            return
        }

        if method == "POST" && path == "/api/display/resolution" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let id = (obj["id"] as? String) ?? ""
            let w = (obj["width"] as? Int) ?? 2560
            let h = (obj["height"] as? Int) ?? 1600
            let hz = (obj["hz"] as? Int) ?? (obj["refresh_hz"] as? Int) ?? 72
            let dpi = (obj["dpi"] as? Int) ?? 0
            let ok = DisplayManager.shared.updateVirtualResolution(id: id, width: w, height: h, hz: hz, dpi: dpi)
            if ok {
                sendHttpJson(fd: fd, status: 200, reason: "OK", json: DisplayManager.shared.stateJson())
            } else {
                sendHttpJson(fd: fd, status: 400, reason: "Bad Request", json: "{\"ok\":false,\"error\":\"resolution_failed\"}")
            }
            return
        }

        if method == "POST" && path == "/api/display/adapt_aspect" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let id = (obj["id"] as? String) ?? ""
            let ratioMilli = (obj["ratio_milli"] as? Int) ?? 1778
            let areaKpix = (obj["area_kpix"] as? Int) ?? 2074
            let res = DisplayManager.shared.adaptAspect(id: id, ratioMilli: ratioMilli, areaKpix: areaKpix)
            if res.ok {
                let json = "{\"ok\":true,\"applied_width\":\(res.w),\"applied_height\":\(res.h)," +
                           "\"applied_hz\":\(res.hz),\"changed\":\(res.changed ? "true" : "false")," +
                           "\"state\":\(DisplayManager.shared.stateJson())}"
                sendHttpJson(fd: fd, status: 200, reason: "OK", json: json)
            } else {
                sendHttpJson(fd: fd, status: 400, reason: "Bad Request", json: "{\"ok\":false,\"error\":\"adapt_aspect_failed\"}")
            }
            return
        }

        if method == "POST" && path == "/api/display/dpi" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let id = (obj["id"] as? String) ?? ""
            let dpi = (obj["dpi"] as? Int) ?? 100
            let ok = DisplayManager.shared.setDpi(id: id, dpi: dpi)
            if ok {
                sendHttpJson(fd: fd, status: 200, reason: "OK", json: DisplayManager.shared.stateJson())
            } else {
                sendHttpJson(fd: fd, status: 400, reason: "Bad Request", json: "{\"ok\":false,\"error\":\"dpi_failed\"}")
            }
            return
        }

        if method == "POST" && path == "/api/display/layout" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let arr = (obj["monitors"] as? [[String: Any]]) ?? []
            var entries: [(id: String, x: Int, y: Int)] = []
            for item in arr {
                if let mid = item["id"] as? String, !mid.isEmpty {
                    let x = (item["x"] as? Int) ?? 0
                    let y = (item["y"] as? Int) ?? 0
                    entries.append((id: mid, x: x, y: y))
                }
            }
            let ok = !entries.isEmpty && DisplayManager.shared.setLayout(entries: entries)
            if ok {
                sendHttpJson(fd: fd, status: 200, reason: "OK", json: DisplayManager.shared.stateJson())
            } else {
                sendHttpJson(fd: fd, status: 400, reason: "Bad Request", json: "{\"ok\":false,\"error\":\"layout_failed\"}")
            }
            return
        }

        if method == "GET" && path == "/api/clipboard" {
            if queryParam(target, "accept") == "any" {
                if let p = ClipboardSyncManager.shared.readCurrentPayload() {
                    let hdr = "HTTP/1.1 200 OK\r\nContent-Type: \(p.mime)\r\nX-Desk2XR-Clip-Hash: \(p.hash)\r\nContent-Length: \(p.bytes.count)\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
                    _ = sendAll(fd: fd, data: Data(hdr.utf8))
                    _ = sendAll(fd: fd, data: p.bytes)
                } else {
                    let hdr = "HTTP/1.1 204 No Content\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
                    _ = sendAll(fd: fd, data: Data(hdr.utf8))
                }
            } else {
                let txt = Data(ClipboardSyncManager.shared.readUtf8Text().utf8)
                let hdr = "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: \(txt.count)\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
                _ = sendAll(fd: fd, data: Data(hdr.utf8))
                _ = sendAll(fd: fd, data: txt)
            }
            return
        }

        if method == "POST" && path == "/api/clipboard" {
            let doPaste = (queryParam(target, "paste") == "1")
            let ct = (headers["content-type"] ?? "").lowercased()
            let ok: Bool
            if ct.contains("image/png") {
                ok = ClipboardSyncManager.shared.writePng(bodyData, doPaste: doPaste)
            } else {
                let str = String(data: bodyData, encoding: .utf8) ?? ""
                ok = ClipboardSyncManager.shared.writeUtf8Text(str, doPaste: doPaste)
            }
            sendHttpJson(fd: fd, status: ok ? 200 : 500, reason: ok ? "OK" : "Internal Server Error", json: "{\"ok\":\(ok ? "true" : "false")}")
            return
        }

        if method == "GET" && path == "/kb_bridge" {
            let kbId = UUID()
            let kb = KbBridgeSession(fd: fd, clientIp: clientIp)
            sessionsLock.lock()
            activeStopClosures[kbId] = { kb.stop() }
            sessionsLock.unlock()
            kb.run()
            sessionsLock.lock()
            activeStopClosures.removeValue(forKey: kbId)
            sessionsLock.unlock()
            return
        }

        if method == "GET" && path == "/audio" {
            handleAudioSession(fd: fd, target: target, clientIp: clientIp)
            return
        }

        if method == "GET" && path == "/xr_view" {
            XrMediaHubMac.shared.handlePushSession(fd: fd, target: target, headers: headers, clientIp: clientIp)
            return
        }

        if method == "POST" && path == "/api/display/fit_window" {
            let obj = (try? JSONSerialization.jsonObject(with: bodyData) as? [String: Any]) ?? [:]
            let id = (obj["id"] as? String) ?? ""
            let res = DisplayManager.shared.fitOverflowingWindows(monitorId: id)
            if res.ok {
                let json = "{\"ok\":true,\"moved\":\(res.moved),\"resized\":\(res.resized)}"
                sendHttpJson(fd: fd, status: 200, reason: "OK", json: json)
            } else {
                let code = (res.error == "monitor_not_found") ? 404 : 500
                let reason = (code == 404) ? "Not Found" : "Internal Server Error"
                sendHttpJson(fd: fd, status: code, reason: reason, json: "{\"ok\":false,\"error\":\"\(jsonEscape(res.error))\"}")
            }
            return
        }

        if method == "POST" && path == "/api/session/disconnect" {
            stopAllStreams()
        DisplayManager.shared.restoreOnExit()
            sendHttpJson(fd: fd, status: 200, reason: "OK", json: "{\"ok\":true}")
            return
        }

        if method == "GET" && path == "/input" {
            let encHdr = (headers["x-desk2xr-input-enc"] ?? "").lowercased()
            let reqAesGcm = encHdr.contains("aes256gcm")
            let protoHdr = headers["x-desk2xr-proto"] ?? ""
            let reqProtoV2 = (Int(protoHdr.trimmingCharacters(in: .whitespacesAndNewlines)) ?? 0) >= 2
            handleInputSession(fd: fd, target: target, clientIp: clientIp, authToken: token, reqAesGcm: reqAesGcm, reqProtoV2: reqProtoV2)
            return
        }

        if method == "GET" && path == "/stream" {
            let encHdr = (headers["x-desk2xr-input-enc"] ?? "").lowercased()
            let reqAesGcm = encHdr.contains("aes256gcm")
            let protoHdr = headers["x-desk2xr-proto"] ?? ""
            let reqProtoV2 = (Int(protoHdr.trimmingCharacters(in: .whitespacesAndNewlines)) ?? 0) >= 2
            handleStreamSession(fd: fd, target: target, clientIp: clientIp, authToken: token, reqAesGcm: reqAesGcm, reqProtoV2: reqProtoV2)
            return
        }

        sendHttpJson(fd: fd, status: 404, reason: "Not Found", json: "{\"ok\":false,\"error\":\"not_found\"}")
    }

    private func handleAudioSession(fd: Int32, target: String, clientIp: String) {
        let enableSpk = (queryParam(target, "spk") != "0")
        let enableMic = (queryParam(target, "mic") == "1")
        let mutePc = (queryParam(target, "mute_pc") != "0")

        guard CGPreflightScreenCaptureAccess() else {
            sendHttpJson(fd: fd, status: 500, reason: "Internal Server Error", json: "{\"ok\":false,\"error\":\"screen_capture_permission_denied\"}")
            return
        }

        let okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-audio\r\nCache-Control: no-cache\r\n\r\n"
        guard sendAll(fd: fd, data: Data(okHdr.utf8)) else { return }

        HostLogger.shared.info("[audio] START (\(clientIp)) spk=\(enableSpk ? 1 : 0) mic=\(enableMic ? 1 : 0) mute_pc=\(mutePc ? 1 : 0)")

        let sendLock = NSLock()
        let aliveLock = NSLock()
        var alive = true
        var lastSentNs = DispatchTime.now().uptimeNanoseconds
        let finishSem = DispatchSemaphore(value: 0)
        let sessionId = UUID()

        let markDead: () -> Void = {
            aliveLock.lock()
            let was = alive
            alive = false
            aliveLock.unlock()
            if was {
                Darwin.shutdown(fd, SHUT_RDWR)
                finishSem.signal()
            }
        }

        let muteGuard = SystemMuteGuard()
        if enableSpk && mutePc {
            muteGuard.muteIfNeeded()
        }

        let sendPcm: (Data) -> Void = { pcm in
            aliveLock.lock()
            let isAlive = alive
            aliveLock.unlock()
            if !isAlive || pcm.isEmpty { return }
            let hdr = AudioWire.encodeHeader(type: AudioWire.typeSpeaker, payloadLen: UInt16(clamping: pcm.count))
            sendLock.lock()
            let ok = self.sendAll(fd: fd, data: hdr) && self.sendAll(fd: fd, data: pcm)
            if ok { lastSentNs = DispatchTime.now().uptimeNanoseconds }
            sendLock.unlock()
            if !ok { markDead() }
        }

        var audioPipe: AudioStreamPipeline?
        if enableSpk {
            let pipe = AudioStreamPipeline(onPcmChunk: sendPcm, onError: { msg in
                HostLogger.shared.warn("[audio] \(msg)")
                markDead()
            })
            let startSem = DispatchSemaphore(value: 0)
            var startErr: Error?
            Task {
                do { try await pipe.start() } catch { startErr = error }
                startSem.signal()
            }
            _ = startSem.wait(timeout: .now() + 5.0)
            if let err = startErr {
                HostLogger.shared.err("[audio] Start failed: \(err.localizedDescription)")
                muteGuard.restore()
                return
            }
            audioPipe = pipe
        }

        var micSink: VirtualMicOutputSink?
        if enableMic {
            let sink = VirtualMicOutputSink()
            if sink.start() {
                micSink = sink
            }
        }

        sessionsLock.lock()
        activeStopClosures[sessionId] = markDead
        sessionsLock.unlock()

        // Keepalive + client disconnect detector
        let keepaliveTimer = DispatchSource.makeTimerSource(queue: DispatchQueue.global(qos: .utility))
        keepaliveTimer.schedule(deadline: .now() + 0.5, repeating: 0.5)
        keepaliveTimer.setEventHandler {
            let nowNs = DispatchTime.now().uptimeNanoseconds
            sendLock.lock()
            let gapMs = (nowNs &- lastSentNs) / 1_000_000
            sendLock.unlock()
            if gapMs >= 450 {
                // 10ms of silence (48kHz stereo PCM16 = 1920 bytes)
                sendPcm(Data(repeating: 0, count: 1920))
            }
        }
        keepaliveTimer.resume()

        // Read loop: parse KDA1 mic frames and forward to optional virtual loopback device
        DispatchQueue.global(qos: .utility).async {
            while true {
                guard let hdr = self.recvExact(fd: fd, count: 8) else {
                    markDead()
                    return
                }
                let magic = hdr.withUnsafeBytes { UInt32(littleEndian: $0.loadUnaligned(fromByteOffset: 0, as: UInt32.self)) }
                if magic != AudioWire.kda1Magic {
                    markDead()
                    return
                }
                let type = hdr.withUnsafeBytes { UInt16(littleEndian: $0.loadUnaligned(fromByteOffset: 4, as: UInt16.self)) }
                let payloadLen = Int(hdr.withUnsafeBytes { UInt16(littleEndian: $0.loadUnaligned(fromByteOffset: 6, as: UInt16.self)) })
                if payloadLen > 0 {
                    guard let payload = self.recvExact(fd: fd, count: payloadLen) else {
                        markDead()
                        return
                    }
                    if type == AudioWire.typeMic {
                        micSink?.writeMonoPcm16(payload)
                        XrMediaHubMac.shared.pushLegacyMicPcm16(payload)
                    }
                }
            }
        }

        finishSem.wait()
        keepaliveTimer.cancel()
        audioPipe?.stop()
        micSink?.stop()
        muteGuard.restore()
        sessionsLock.lock()
        activeStopClosures.removeValue(forKey: sessionId)
        sessionsLock.unlock()
        HostLogger.shared.info("[audio] END (\(clientIp))")
    }

    private func handleInputSession(
        fd: Int32,
        target: String,
        clientIp: String,
        authToken: String,
        reqAesGcm: Bool,
        reqProtoV2: Bool
    ) {
        let keyHex = queryParam(target, "key")
        guard !keyHex.isEmpty, keyHex.count <= 16,
              let sessKey = UInt64(keyHex, radix: 16), sessKey != 0,
              let disc = discovery else {
            sendHttpJson(fd: fd, status: 400, reason: "Bad Request", json: "{\"ok\":false,\"error\":\"invalid_key\"}")
            return
        }
        guard let streamTarget = disc.findUdpTarget(key: sessKey),
              streamTarget.isAlive(),
              streamTarget.authToken.isEmpty || constantTimeEquals(streamTarget.authToken, authToken) else {
            sendHttpJson(fd: fd, status: 404, reason: "Not Found", json: "{\"ok\":false,\"error\":\"stream_not_found\"}")
            return
        }

        var encEnabled = false
        var useProtoV2 = false
        var encNonceHex = ""
        var auxV1: InputAesGcmCipher? = nil
        var auxV2: V2SessionCiphers? = nil

        if reqAesGcm && !authToken.isEmpty {
            let nonce = ProtoV2.generateNonceHex()
            if let v1 = InputAesGcmCipher(authToken: authToken, nonceHex: nonce) {
                encEnabled = true
                encNonceHex = nonce
                auxV1 = v1
                if reqProtoV2, let v2 = V2SessionCiphers(authToken: authToken, nonceHex: nonce, dir: ProtoV2.dirC2H) {
                    useProtoV2 = true
                    auxV2 = v2
                }
            }
        }
        if streamTarget.v1Cipher != nil && !encEnabled {
            sendHttpJson(fd: fd, status: 400, reason: "Bad Request", json: "{\"ok\":false,\"error\":\"encryption_required\"}")
            return
        }

        var one: Int32 = 1
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, socklen_t(MemoryLayout<Int32>.size))
        var sndBuf: Int32 = 32768
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndBuf, socklen_t(MemoryLayout<Int32>.size))

        var okHdr = "HTTP/1.1 200 OK\r\n" +
                    "Content-Type: application/x-desk2xr-input\r\n" +
                    "Cache-Control: no-cache\r\n"
        if encEnabled { okHdr += "X-Desk2XR-Input-Nonce: \(encNonceHex)\r\n" }
        if useProtoV2 { okHdr += "X-Desk2XR-Proto: 2\r\n" }
        okHdr += "\r\n"
        guard sendAll(fd: fd, data: Data(okHdr.utf8)) else { return }

        let aliveLock = NSLock()
        var alive = true
        let sessionId = UUID()
        let markDead: () -> Void = {
            aliveLock.lock()
            let was = alive
            alive = false
            aliveLock.unlock()
            if was { Darwin.shutdown(fd, SHUT_RDWR) }
        }
        sessionsLock.lock()
        activeStopClosures[sessionId] = markDead
        sessionsLock.unlock()

        HostLogger.shared.info("[input] ATTACH key=\(keyHex) (\(clientIp)) proto=\(useProtoV2 ? "v2" : "v1")")
        while streamTarget.isAlive() {
            aliveLock.lock()
            let isAlive = alive
            aliveLock.unlock()
            if !isAlive { break }

            if encEnabled {
                guard let magicData = recvExact(fd: fd, count: 4) else { break }
                let magic = magicData.withUnsafeBytes { UInt32(littleEndian: $0.loadUnaligned(fromByteOffset: 0, as: UInt32.self)) }
                if magic == ProtoV2.kde2Magic && useProtoV2 {
                    guard let restHdr = recvExact(fd: fd, count: 16) else { break }
                    var hdrRaw = Data(capacity: 20)
                    hdrRaw.append(magicData)
                    hdrRaw.append(restHdr)
                    guard let k2h = Kde2Header.parse(hdrRaw),
                          k2h.ver == ProtoV2.protoVer2,
                          Int(k2h.payloadLen) <= ProtoV2.maxPayload else { break }
                    let ctLen = Int(k2h.payloadLen)
                    guard let ctAndTag = recvExact(fd: fd, count: ctLen + 16) else { break }
                    if let ch = auxV2?.channel(k2h.chan),
                       let plain = ch.decryptKde2(hdr: k2h, hdrRaw: hdrRaw, ct: ctAndTag.subdata(in: 0..<ctLen), tag: ctAndTag.subdata(in: ctLen..<(ctLen + 16))) {
                        streamTarget.handleV2Plain(chan: k2h.chan, type: UInt8(truncatingIfNeeded: k2h.type), plain: plain)
                    }
                } else if magic == ProtoV2.kde1Magic {
                    guard let rest = recvExact(fd: fd, count: 36) else { break }
                    var pkt40 = Data(capacity: 40)
                    pkt40.append(magicData)
                    pkt40.append(rest)
                    if let plain12 = auxV1?.decryptKde1(pkt40) {
                        streamTarget.handlePlainKdi12(plain12)
                    }
                } else {
                    break
                }
            } else {
                guard let pktData = recvExact(fd: fd, count: KdiPacket.byteSize) else { break }
                if let pkt = pktData.withUnsafeBytes({ KdiPacket.decode(from: $0) }) {
                    if pkt.cmd == KdiCmd.windowFocus {
                        streamTarget.onWindowFocus?(pkt.buttonOrDelta != 0)
                    } else if pkt.cmd != KdiCmd.requestIdr {
                        streamTarget.onUserInput?()
                    }
                    streamTarget.input.handlePacket(pkt, displayBounds: streamTarget.currentBounds()) {
                        streamTarget.onForceKeyframe?()
                    }
                }
            }
        }
        sessionsLock.lock()
        activeStopClosures.removeValue(forKey: sessionId)
        sessionsLock.unlock()
        HostLogger.shared.info("[input] DETACH key=\(keyHex) (\(clientIp))")
    }

    private func recvExact(fd: Int32, count: Int) -> Data? {
        if count == 0 { return Data() }
        var buf = [UInt8](repeating: 0, count: count)
        var got = 0
        while got < count {
            let n = buf.withUnsafeMutableBytes { raw -> Int in
                guard let base = raw.baseAddress else { return -1 }
                return Darwin.recv(fd, base.advanced(by: got), count - got, 0)
            }
            if n <= 0 { return nil }
            got += n
        }
        return Data(buf)
    }

    private func handleStreamSession(
        fd: Int32,
        target: String,
        clientIp: String,
        authToken: String = "",
        reqAesGcm: Bool = false,
        reqProtoV2: Bool = false
    ) {
        let srcType = queryParam(target, "type")
        let isWindow = (srcType == "window")
        let id = queryParam(target, "id")
        let codecReq = queryParam(target, "codec").lowercased()
        let useHevc = (codecReq != "h264" && codecReq != "avc")
        let use10Bit = useHevc && (codecReq == "hevc10" || codecReq == "hevc_10bit") && VideoStreamPipeline.supportsHevcMain10
        let fpsReq = Int(queryParam(target, "fps")) ?? 60
        let brReq = Int(queryParam(target, "bitrate")) ?? 30_000_000
        let maxEdgeReq = Int(queryParam(target, "max_edge")) ?? 0

        guard CGPreflightScreenCaptureAccess() else {
            HostLogger.shared.err("[stream] Screen Recording permission not granted!")
            sendHttpJson(fd: fd, status: 500, reason: "Internal Server Error", json: "{\"ok\":false,\"error\":\"screen_capture_permission_denied\"}")
            return
        }

        var targetDisplayId: CGDirectDisplayID = CGMainDisplayID()
        var targetWindowId: CGWindowID? = nil
        var streamLabel = id
        var initialBounds = CGDisplayBounds(targetDisplayId)

        if isWindow {
            guard let win = DisplayManager.shared.resolveWindow(id: id) else {
                sendHttpJson(fd: fd, status: 404, reason: "Not Found", json: "{\"ok\":false,\"error\":\"window_not_found\"}")
                return
            }
            targetWindowId = win.windowID
            streamLabel = win.id
            initialBounds = DisplayManager.shared.windowBounds(windowID: win.windowID) ?? CGRect(x: win.x, y: win.y, width: win.width, height: win.height)
        } else {
            guard let mon = DisplayManager.shared.resolveDisplay(id: id) else {
                sendHttpJson(fd: fd, status: 404, reason: "Not Found", json: "{\"ok\":false,\"error\":\"display_not_found\"}")
                return
            }
            targetDisplayId = mon.displayID
            streamLabel = mon.id
            initialBounds = CGDisplayBounds(mon.displayID)
        }

        var udpKey: UInt64 = 0
        _ = SecRandomCopyBytes(kSecRandomDefault, MemoryLayout<UInt64>.size, &udpKey)
        if udpKey == 0 { udpKey = 1 }

        // Negotiate AES-256-GCM + Proto v2
        var encEnabled = false
        var useProtoV2 = false
        var encNonceHex = ""
        var tcpV1Cipher: InputAesGcmCipher? = nil
        var udpV1Cipher: InputAesGcmCipher? = nil
        var tcpV2Ciphers: V2SessionCiphers? = nil
        var udpV2Ciphers: V2SessionCiphers? = nil

        if reqAesGcm && !authToken.isEmpty {
            let nonce = ProtoV2.generateNonceHex()
            if let tv1 = InputAesGcmCipher(authToken: authToken, nonceHex: nonce),
               let uv1 = InputAesGcmCipher(authToken: authToken, nonceHex: nonce) {
                encEnabled = true
                encNonceHex = nonce
                tcpV1Cipher = tv1
                udpV1Cipher = uv1
                if reqProtoV2,
                   let tv2 = V2SessionCiphers(authToken: authToken, nonceHex: nonce, dir: ProtoV2.dirC2H),
                   let uv2 = V2SessionCiphers(authToken: authToken, nonceHex: nonce, dir: ProtoV2.dirC2H) {
                    useProtoV2 = true
                    tcpV2Ciphers = tv2
                    udpV2Ciphers = uv2
                }
            }
        }

        let isUsb = (clientIp == "127.0.0.1" || clientIp == "::1")
        let isTailscale = clientIp.hasPrefix("100.")
        let abr = StreamAbrController(initialBps: brReq, isUsb: isUsb, isTailscale: isTailscale)

        let sendLock = NSLock()
        let aliveLock = NSLock()
        var sessionAlive = true
        let sessionId = UUID()
        let inputInjector = InputInjector()
        let finishSem = DispatchSemaphore(value: 0)
        var lastW = 0
        var lastH = 0
        var frameSeq: UInt32 = 0

        let markDead: () -> Void = {
            aliveLock.lock()
            let wasAlive = sessionAlive
            sessionAlive = false
            aliveLock.unlock()
            if wasAlive {
                Darwin.shutdown(fd, SHUT_RDWR)
                finishSem.signal()
            }
        }

        let pipeline = VideoStreamPipeline(
            displayID: targetDisplayId,
            windowID: targetWindowId,
            fps: fpsReq,
            bitrate: brReq,
            useHevc: useHevc,
            use10Bit: use10Bit,
            maxEdge: maxEdgeReq,
            onFrame: { frame in
                aliveLock.lock()
                let alive = sessionAlive
                aliveLock.unlock()
                if !alive { return }

                var flags: UInt16 = 0
                if frame.isKeyframe { flags |= KdvFlag.keyframe }
                if frame.isHevc { flags |= KdvFlag.hevc }
                if frame.is10Bit { flags |= KdvFlag.bit10 }
                if frame.width != lastW || frame.height != lastH {
                    if lastW != 0 { flags |= KdvFlag.resChanged }
                    lastW = frame.width
                    lastH = frame.height
                }

                let hdrData: Data
                if useProtoV2 {
                    frameSeq &+= 1
                    if frameSeq == 0 { frameSeq = 1 }
                    let sendTsUs = DispatchTime.now().uptimeNanoseconds / 1000
                    let cid: UInt8 = frame.isHevc ? (frame.is10Bit ? 2 : 1) : 0
                    hdrData = ProtoV2.encodeKdv2Header(
                        flags: flags,
                        width: UInt16(clamping: frame.width),
                        height: UInt16(clamping: frame.height),
                        codecId: cid,
                        abrTier: abr.tier,
                        frameId: frameSeq,
                        ptsUs: frame.ptsUs,
                        hostSendTsUs: sendTsUs,
                        payloadLen: UInt32(frame.data.count)
                    )
                } else {
                    let hdr = KdvHeader(
                        flags: flags,
                        width: UInt16(clamping: frame.width),
                        height: UInt16(clamping: frame.height),
                        ptsUs: frame.ptsUs,
                        payloadLen: UInt32(frame.data.count)
                    )
                    hdrData = hdr.encode()
                }

                sendLock.lock()
                let ok1 = self.sendAll(fd: fd, data: hdrData)
                let ok2 = ok1 && self.sendAll(fd: fd, data: frame.data)
                sendLock.unlock()
                if !ok2 {
                    markDead()
                }
            },
            onError: { errMsg in
                HostLogger.shared.warn("[stream] \(errMsg)")
                markDead()
            }
        )

        let handleFeedback: (D2xFeedbackPayload) -> Void = { fb in
            if let newBps = abr.onFeedback(fb) {
                pipeline.updateBitrate(newBps)
            }
        }
        let handleDeck: (UInt8) -> Void = { actId in
            DeckActionRunner.execute(actionId: actId)
        }

        let liveBoundsFn: () -> CGRect = {
            targetWindowId.flatMap { DisplayManager.shared.windowBounds(windowID: $0) } ?? CGDisplayBounds(targetDisplayId)
        }

        let udpTarget = UdpSessionTarget(
            key: udpKey,
            authToken: authToken,
            bounds: initialBounds,
            input: inputInjector,
            v1Cipher: udpV1Cipher,
            v2Ciphers: udpV2Ciphers,
            onFeedback: handleFeedback,
            onDeckAction: handleDeck,
            onForceKeyframe: { pipeline.forceKeyframe() },
            onWindowFocus: { focused in pipeline.setWindowFocused(focused) },
            onUserInput: { pipeline.noteUserInput() },
            boundsProvider: liveBoundsFn
        )

        let startSem = DispatchSemaphore(value: 0)
        var startError: Error?
        var encSize: (Int, Int) = (0, 0)
        Task {
            do {
                encSize = try await pipeline.start()
            } catch {
                startError = error
            }
            startSem.signal()
        }
        _ = startSem.wait(timeout: .now() + 5.0)
        if let err = startError {
            HostLogger.shared.err("[stream] Failed to start capture: \(err.localizedDescription)")
            sendHttpJson(fd: fd, status: 500, reason: "Internal Server Error", json: "{\"ok\":false,\"error\":\"capture_start_failed\"}")
            return
        }

        var sndBuf: Int32 = isUsb ? 524_288 : 262_144
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndBuf, socklen_t(MemoryLayout<Int32>.size))

        let keyHex = String(format: "%016llx", udpKey)
        var okHdr = "HTTP/1.1 200 OK\r\n" +
                    "Content-Type: application/x-desk2xr-h264\r\n" +
                    "Cache-Control: no-cache\r\n" +
                    "X-Desk2XR-Tcp-Input: 1\r\n" +
                    "X-Desk2XR-Udp-Input: \(udpPort),\(keyHex)\r\n"
        if encEnabled {
            okHdr += "X-Desk2XR-Input-Nonce: \(encNonceHex)\r\n"
        }
        if useProtoV2 {
            okHdr += "X-Desk2XR-Proto: 2\r\n"
        }
        okHdr += "\r\n"

        sendLock.lock()
        let hdrSent = sendAll(fd: fd, data: Data(okHdr.utf8))
        sendLock.unlock()
        guard hdrSent else {
            pipeline.stop()
            return
        }

        HostLogger.shared.info("[stream] START target=\(streamLabel) (\(clientIp)) proto=\(useProtoV2 ? "v2" : "v1") enc=\(encEnabled ? "aes256gcm" : "plain") codec=\(useHevc ? (use10Bit ? "HEVC10" : "HEVC") : "H264") \(encSize.0)x\(encSize.1) @ \(fpsReq)fps \(brReq)bps")

        discovery?.registerUdpTarget(udpTarget)
        sessionsLock.lock()
        activeStopClosures[sessionId] = markDead
        sessionsLock.unlock()

        DispatchQueue.global(qos: .userInteractive).async {
            while true {
                aliveLock.lock()
                let alive = sessionAlive
                aliveLock.unlock()
                if !alive { break }

                let curBounds = targetWindowId.flatMap { DisplayManager.shared.windowBounds(windowID: $0) } ?? CGDisplayBounds(targetDisplayId)
                udpTarget.updateBounds(curBounds)

                if encEnabled {
                    guard let magicData = self.recvExact(fd: fd, count: 4) else {
                        markDead()
                        return
                    }
                    let magic = magicData.withUnsafeBytes { UInt32(littleEndian: $0.loadUnaligned(fromByteOffset: 0, as: UInt32.self)) }

                    if magic == ProtoV2.kde2Magic && useProtoV2 {
                        guard let restHdr = self.recvExact(fd: fd, count: 16) else {
                            markDead()
                            return
                        }
                        var hdrRaw = Data(capacity: 20)
                        hdrRaw.append(magicData)
                        hdrRaw.append(restHdr)
                        guard let k2h = Kde2Header.parse(hdrRaw),
                              k2h.ver == ProtoV2.protoVer2,
                              Int(k2h.payloadLen) <= ProtoV2.maxPayload else {
                            markDead()
                            return
                        }
                        let ctLen = Int(k2h.payloadLen)
                        guard let ctAndTag = self.recvExact(fd: fd, count: ctLen + 16) else {
                            markDead()
                            return
                        }
                        if let ch = tcpV2Ciphers?.channel(k2h.chan),
                           let plain = ch.decryptKde2(hdr: k2h, hdrRaw: hdrRaw, ct: ctAndTag.subdata(in: 0..<ctLen), tag: ctAndTag.subdata(in: ctLen..<(ctLen + 16))) {
                            if k2h.chan == ProtoV2.chanInput && plain.count == 12 {
                                udpTarget.handlePlainKdi12(plain)
                            } else if k2h.chan == ProtoV2.chanFeedback &&
                                      k2h.type == ProtoV2.typeFeedbackMetrics,
                                      let fb = D2xFeedbackPayload.parse(plain) {
                                handleFeedback(fb)
                            } else if k2h.chan == ProtoV2.chanDeck && plain.count == 8 {
                                if k2h.type == ProtoV2.typeDeckAction {
                                    handleDeck(plain[2])
                                }
                            }
                        }
                    } else if magic == ProtoV2.kde1Magic {
                        guard let rest = self.recvExact(fd: fd, count: 36) else {
                            markDead()
                            return
                        }
                        var pkt40 = Data(capacity: 40)
                        pkt40.append(magicData)
                        pkt40.append(rest)
                        if let plain12 = tcpV1Cipher?.decryptKde1(pkt40) {
                            udpTarget.handlePlainKdi12(plain12)
                        }
                    } else {
                        markDead()
                        return
                    }
                } else {
                    guard let pktData = self.recvExact(fd: fd, count: KdiPacket.byteSize) else {
                        markDead()
                        return
                    }
                    let decoded = pktData.withUnsafeBytes { KdiPacket.decode(from: $0) }
                    if let pkt = decoded {
                        if pkt.cmd == KdiCmd.windowFocus {
                            pipeline.setWindowFocused(pkt.buttonOrDelta != 0)
                        } else if pkt.cmd != KdiCmd.requestIdr {
                            pipeline.noteUserInput()
                        }
                        inputInjector.handlePacket(pkt, displayBounds: udpTarget.currentBounds()) {
                            pipeline.forceKeyframe()
                        }
                    }
                }
            }
        }

        finishSem.wait()
        pipeline.stop()
        inputInjector.releaseAll()
        discovery?.unregisterUdpTarget(key: udpKey)
        sessionsLock.lock()
        activeStopClosures.removeValue(forKey: sessionId)
        let remaining = activeStopClosures.count
        let serverStillRunning = running
        sessionsLock.unlock()
        if remaining == 0 && serverStillRunning {
            let dm = DisplayManager.shared
            if dm.isArOnlyMode || dm.isBlackoutEnabled {
                DispatchQueue.global(qos: .utility).asyncAfter(deadline: .now() + 6.0) { [weak self] in
                    guard let self = self, self.running, self.activeSessionCount == 0 else { return }
                    let mgr = DisplayManager.shared
                    let wasBlackout = mgr.isBlackoutEnabled
                    let wasArOnly = mgr.isArOnlyMode
                    guard wasBlackout || wasArOnly else { return }
                    if wasBlackout {
                        _ = mgr.lockWorkstation()
                        usleep(60_000)
                        mgr.restoreOnExit()
                    } else {
                        mgr.restoreOnExit()
                        _ = mgr.lockWorkstation()
                    }
                    HostLogger.shared.info("[security] Safety fallback restored displays and locked macOS session")
                }
            }
        }
        HostLogger.shared.info("[stream] END target=\(streamLabel) (\(clientIp))")
    }

    private func readHttpHeaders(fd: Int32) -> (String, Data)? {
        var tv = timeval(tv_sec: 10, tv_usec: 0)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
        var buf = Data()
        var chunk = [UInt8](repeating: 0, count: 4096)
        let delim = Data("\r\n\r\n".utf8)
        while buf.count < 32768 {
            let n = Darwin.recv(fd, &chunk, chunk.count, 0)
            if n <= 0 { return nil }
            buf.append(chunk, count: n)
            if let range = buf.range(of: delim) {
                let hdrData = buf[..<range.lowerBound]
                let rest = Data(buf[range.upperBound...])
                var noTimeout = timeval(tv_sec: 0, tv_usec: 0)
                setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &noTimeout, socklen_t(MemoryLayout<timeval>.size))
                return (String(data: hdrData, encoding: .utf8) ?? "", rest)
            }
        }
        return nil
    }

    private func readRemainingBody(fd: Int32, initial: Data, totalLen: Int) -> Data {
        var out = initial
        var chunk = [UInt8](repeating: 0, count: 4096)
        while out.count < totalLen {
            let need = min(chunk.count, totalLen - out.count)
            let n = Darwin.recv(fd, &chunk, need, 0)
            if n <= 0 { break }
            out.append(chunk, count: n)
        }
        return out
    }

    private func sendHttpJson(fd: Int32, status: Int, reason: String, json: String) {
        let body = Data(json.utf8)
        let hdr = "HTTP/1.1 \(status) \(reason)\r\n" +
                  "Content-Type: application/json; charset=utf-8\r\n" +
                  "Content-Length: \(body.count)\r\n" +
                  "Connection: close\r\n\r\n"
        _ = sendAll(fd: fd, data: Data(hdr.utf8))
        _ = sendAll(fd: fd, data: body)
    }

    private func sendAll(fd: Int32, data: Data) -> Bool {
        return data.withUnsafeBytes { raw -> Bool in
            guard let base = raw.baseAddress else { return true }
            var sent = 0
            while sent < raw.count {
                let n = Darwin.send(fd, base.advanced(by: sent), raw.count - sent, 0)
                if n <= 0 { return false }
                sent += n
            }
            return true
        }
    }

    private func queryParam(_ target: String, _ key: String) -> String {
        guard let qIdx = target.firstIndex(of: "?") else { return "" }
        let query = target[target.index(after: qIdx)...]
        for pair in query.split(separator: "&") {
            let kv = pair.split(separator: "=", maxSplits: 1)
            if kv.count == 2 && String(kv[0]) == key {
                return String(kv[1]).removingPercentEncoding ?? String(kv[1])
            }
        }
        return ""
    }

    private func extractToken(headers: [String: String], target: String) -> String {
        let qTok = queryParam(target, "token")
        if !qTok.isEmpty { return qTok }
        if let auth = headers["authorization"], auth.lowercased().hasPrefix("bearer ") {
            return String(auth.dropFirst(7)).trimmingCharacters(in: .whitespaces)
        }
        return ""
    }
}
