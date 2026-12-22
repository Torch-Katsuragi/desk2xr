import Foundation
import Darwin

// Built-in stdio MCP (Model Context Protocol) JSON-RPC 2.0 server for Desk2XR macOS Host.
// Connects strictly to localhost media hub (127.0.0.1:49164..49170) with Host header guard.
final class Desk2XRMcpServer {
    private let version: String
    private let preferredPort: UInt16
    private static var clipSeq: UInt32 = 0

    init(version: String, preferredPort: UInt16 = 0) {
        self.version = version
        self.preferredPort = preferredPort
    }

    func runStdio() -> Int32 {
        while let line = readLineBinary() {
            let trimmed = line.trimmingCharacters(in: CharacterSet(charactersIn: "\r\n"))
            if trimmed.isEmpty { continue }

            let body: String
            var lspFramed = false
            if trimmed.lowercased().hasPrefix("content-length:") {
                lspFramed = true
                var contentLen = Int(trimmed.dropFirst(15).trimmingCharacters(in: .whitespaces)) ?? 0
                while let hdrLine = readLineBinary() {
                    let h = hdrLine.trimmingCharacters(in: CharacterSet(charactersIn: "\r\n"))
                    if h.isEmpty { break }
                    if h.lowercased().hasPrefix("content-length:") {
                        contentLen = Int(h.dropFirst(15).trimmingCharacters(in: .whitespaces)) ?? contentLen
                    }
                }
                guard contentLen > 0, contentLen <= 16 * 1024 * 1024,
                      let data = readExactBytes(count: contentLen),
                      let str = String(data: data, encoding: .utf8) else {
                    break
                }
                body = str
            } else {
                body = trimmed
            }

            let reply = handleMessage(body)
            guard !reply.isEmpty else { continue }
            let outData = Data(reply.utf8)
            if lspFramed {
                let hdr = Data("Content-Length: \(outData.count)\r\n\r\n".utf8)
                writeStdout(hdr)
                writeStdout(outData)
            } else {
                writeStdout(outData)
                writeStdout(Data([0x0A]))
            }
            fflush(stdout)
        }
        return 0
    }

    func handleMessage(_ msg: String) -> String {
        guard let data = msg.data(using: .utf8),
              let obj = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] else {
            return makeError(id: NSNull(), code: -32700, message: "Parse error")
        }
        let method = (obj["method"] as? String) ?? ""
        guard let idVal = obj["id"], !method.hasPrefix("notifications/") else {
            return ""
        }

        switch method {
        case "initialize":
            let params = (obj["params"] as? [String: Any]) ?? [:]
            let reqProto = (params["protocolVersion"] as? String) ?? "2024-11-05"
            let proto = (reqProto == "2025-03-26" || reqProto == "2024-11-05") ? reqProto : "2024-11-05"
            return makeResult(id: idVal, result: [
                "protocolVersion": proto,
                "capabilities": ["tools": [String: Any]()],
                "serverInfo": ["name": "desk2xr-xr-view", "version": version]
            ])

        case "ping":
            return makeResult(id: idVal, result: [String: Any]())

        case "tools/list":
            let tools: [[String: Any]] = [
                [
                    "name": "desk2xr_xr_view_status",
                    "description": "Check Desk2XR AURA View reverse stream status, resolution, FPS, recording state, and audio mixer levels on localhost.",
                    "inputSchema": ["type": "object", "properties": [String: Any](), "additionalProperties": false]
                ],
                [
                    "name": "desk2xr_xr_view_snapshot",
                    "description": "Capture the latest JPEG frame from the active Desk2XR AURA View reverse stream.",
                    "inputSchema": [
                        "type": "object",
                        "properties": [
                            "max_edge": ["type": "integer", "minimum": 256, "maximum": 1920, "default": 1280, "description": "Maximum edge length in pixels."],
                            "quality": ["type": "integer", "minimum": 30, "maximum": 95, "default": 80, "description": "JPEG quality (30-95)."]
                        ],
                        "additionalProperties": false
                    ]
                ],
                [
                    "name": "desk2xr_xr_view_audio_clip",
                    "description": "Record a short PCM16 WAV clip from the Desk2XR AURA View loopback audio stream and return base64 audio plus level stats.",
                    "inputSchema": [
                        "type": "object",
                        "properties": [
                            "duration_ms": ["type": "integer", "minimum": 500, "maximum": 15000, "default": 3000, "description": "Clip duration in milliseconds."],
                            "sample_rate": ["type": "integer", "enum": [16000, 48000], "default": 16000, "description": "16000 (mono) or 48000 (stereo)."]
                        ],
                        "additionalProperties": false
                    ]
                ]
            ]
            return makeResult(id: idVal, result: ["tools": tools])

        case "tools/call":
            let params = (obj["params"] as? [String: Any]) ?? [:]
            let name = (params["name"] as? String) ?? ""
            let args = (params["arguments"] as? [String: Any]) ?? [:]
            switch name {
            case "desk2xr_xr_view_status":
                return makeResult(id: idVal, result: toolStatus())
            case "desk2xr_xr_view_snapshot":
                let maxEdge = max(256, min(1920, (args["max_edge"] as? Int) ?? 1280))
                let quality = max(30, min(95, (args["quality"] as? Int) ?? 80))
                return makeResult(id: idVal, result: toolSnapshot(maxEdge: maxEdge, quality: quality))
            case "desk2xr_xr_view_audio_clip":
                let durationMs = max(500, min(15000, (args["duration_ms"] as? Int) ?? 3000))
                let rate = ((args["sample_rate"] as? Int) == 48000) ? 48000 : 16000
                return makeResult(id: idVal, result: toolAudioClip(durationMs: durationMs, sampleRate: rate))
            default:
                return makeError(id: idVal, code: -32602, message: "Unknown tool: \(name)")
            }

        default:
            return makeError(id: idVal, code: -32601, message: "Method not found: \(method)")
        }
    }

    private func toolStatus() -> [String: Any] {
        guard let (_, statusJson) = discoverMediaPort() else {
            return makeToolText("{\"ok\":true,\"host_reachable\":false,\"active\":false,\"message\":\"Desk2XR Host localhost media hub not reachable on 127.0.0.1:49164-49170.\"}", isError: false)
        }
        return makeToolText(statusJson, isError: false)
    }

    private func toolSnapshot(maxEdge: Int, quality: Int) -> [String: Any] {
        guard let (port, _) = discoverMediaPort() else {
            return makeToolText("Desk2XR Host is not running or media hub (127.0.0.1:49164-49170) is unreachable.", isError: true)
        }
        let resp = httpGetLoopback(port: port, path: "/api/xr_view/frame.jpg?max_edge=\(maxEdge)&q=\(quality)", timeoutMs: 3500)
        guard resp.status == 200, resp.body.count >= 4, resp.body[0] == 0xFF, resp.body[1] == 0xD8 else {
            return makeToolText("No active AURA View frame available (HTTP \(resp.status)). Start AURA View streaming from the headset first.", isError: true)
        }
        let b64 = resp.body.base64EncodedString()
        let meta = "{\"ok\":true,\"media_port\":\(port),\"bytes\":\(resp.body.count),\"max_edge\":\(maxEdge),\"quality\":\(quality)}"
        return [
            "content": [
                ["type": "image", "data": b64, "mimeType": "image/jpeg"],
                ["type": "text", "text": meta]
            ],
            "isError": false
        ]
    }

    private func toolAudioClip(durationMs: Int, sampleRate: Int) -> [String: Any] {
        guard let (port, _) = discoverMediaPort() else {
            return makeToolText("Desk2XR Host is not running or media hub (127.0.0.1:49164-49170) is unreachable.", isError: true)
        }
        let fd = connectLoopback(port: port, timeoutMs: durationMs + 3000)
        guard fd >= 0 else {
            return makeToolText("Failed to connect to localhost media hub audio endpoint.", isError: true)
        }
        defer { Darwin.close(fd) }
        let req = "GET /api/xr_view/audio.wav?rate=\(sampleRate) HTTP/1.1\r\nHost: 127.0.0.1:\(port)\r\nConnection: close\r\n\r\n"
        guard sendAll(fd: fd, data: Data(req.utf8)) else {
            return makeToolText("Failed to send audio.wav request.", isError: true)
        }

        var raw = Data()
        var tmp = [UInt8](repeating: 0, count: 4096)
        let sep = Data("\r\n\r\n".utf8)
        var hdrEnd: Data.Index? = nil
        while hdrEnd == nil && raw.count < 32768 {
            let n = Darwin.recv(fd, &tmp, tmp.count, 0)
            if n <= 0 { break }
            raw.append(tmp, count: n)
            hdrEnd = raw.range(of: sep)?.lowerBound
        }
        guard let he = hdrEnd else {
            return makeToolText("Invalid HTTP response from /api/xr_view/audio.wav.", isError: true)
        }
        let hdrStr = String(data: raw[..<he], encoding: .utf8) ?? ""
        let code = hdrStr.split(separator: " ").dropFirst().first.flatMap { Int($0) } ?? 0
        guard code == 200 else {
            return makeToolText("Audio stream unavailable (HTTP \(code)).", isError: true)
        }

        var streamData = Data(raw[(he + 4)...])
        while streamData.count < 44 {
            let n = Darwin.recv(fd, &tmp, tmp.count, 0)
            if n <= 0 { break }
            streamData.append(tmp, count: n)
        }
        guard streamData.count >= 44, String(data: streamData.prefix(4), encoding: .ascii) == "RIFF" else {
            return makeToolText("Invalid WAV header from media hub.", isError: true)
        }
        var ch = Int(streamData.withUnsafeBytes { UInt16(littleEndian: $0.loadUnaligned(fromByteOffset: 22, as: UInt16.self)) })
        var rate = Int(streamData.withUnsafeBytes { UInt32(littleEndian: $0.loadUnaligned(fromByteOffset: 24, as: UInt32.self)) })
        if ch <= 0 || ch > 2 { ch = (sampleRate == 48000) ? 2 : 1 }
        if rate < 8000 || rate > 96000 { rate = sampleRate }

        let targetBytes = (rate * ch * 2 * durationMs) / 1000
        var pcm = Data(streamData.dropFirst(44))
        let deadline = Date().addingTimeInterval(Double(durationMs + 2000) / 1000.0)
        while pcm.count < targetBytes && Date() < deadline {
            let want = min(tmp.count, targetBytes - pcm.count)
            let n = Darwin.recv(fd, &tmp, want, 0)
            if n <= 0 { break }
            pcm.append(tmp, count: n)
        }
        if pcm.count > targetBytes { pcm.removeSubrange(targetBytes..<pcm.count) }
        if pcm.count % 2 != 0 { pcm.removeLast() }
        guard !pcm.isEmpty else {
            return makeToolText("No PCM audio bytes received from media hub.", isError: true)
        }

        let samples = pcm.count / 2
        var sumSq = 0.0
        var peak = 0.0
        pcm.withUnsafeBytes { raw in
            let p = raw.bindMemory(to: Int16.self)
            for i in 0..<samples {
                let v = abs(Double(Int16(littleEndian: p[i]))) / 32768.0
                sumSq += v * v
                if v > peak { peak = v }
            }
        }
        let rms = sqrt(sumSq / Double(max(1, samples)))
        let rmsDb = rms > 1e-6 ? 20.0 * log10(rms) : -120.0
        let peakDb = peak > 1e-6 ? 20.0 * log10(peak) : -120.0

        let wav = buildWav(sampleRate: UInt32(rate), channels: UInt16(ch), pcm: pcm)
        Self.clipSeq &+= 1
        let path = NSTemporaryDirectory() + "Desk2XR_mcp_clip_\(getpid())_\(Self.clipSeq).wav"
        Darwin.unlink(path)
        let wfd = Darwin.open(path, O_WRONLY | O_CREAT | O_EXCL, 0o600)
        if wfd >= 0 {
            wav.withUnsafeBytes { ptr in
                guard let base = ptr.baseAddress else { return }
                var written = 0
                while written < wav.count {
                    let n = Darwin.write(wfd, base.advanced(by: written), wav.count - written)
                    if n <= 0 { break }
                    written += n
                }
            }
            Darwin.close(wfd)
        }
        let actualMs = (pcm.count * 1000) / max(1, rate * ch * 2)
        let stats = String(format: "{\"ok\":true,\"wav_path\":\"%@\",\"duration_ms\":%d,\"sample_rate\":%d,\"channels\":%d,\"bytes\":%d,\"rms_dbfs\":%.1f,\"peak_dbfs\":%.1f}",
                           jsonEscape(path), actualMs, rate, ch, wav.count, rmsDb, peakDb)
        return [
            "content": [
                ["type": "audio", "data": wav.base64EncodedString(), "mimeType": "audio/wav"],
                ["type": "text", "text": stats]
            ],
            "isError": false
        ]
    }

    private func buildWav(sampleRate: UInt32, channels: UInt16, pcm: Data) -> Data {
        var out = Data(capacity: 44 + pcm.count)
        let dataBytes = UInt32(pcm.count)
        let byteRate = sampleRate * UInt32(channels) * 2
        let blockAlign = channels * 2
        func u16(_ v: UInt16) { var le = v.littleEndian; withUnsafeBytes(of: &le) { out.append(contentsOf: $0) } }
        func u32(_ v: UInt32) { var le = v.littleEndian; withUnsafeBytes(of: &le) { out.append(contentsOf: $0) } }
        out.append(contentsOf: "RIFF".utf8); u32(36 + dataBytes)
        out.append(contentsOf: "WAVE".utf8)
        out.append(contentsOf: "fmt ".utf8); u32(16); u16(1); u16(channels); u32(sampleRate); u32(byteRate); u16(blockAlign); u16(16)
        out.append(contentsOf: "data".utf8); u32(dataBytes)
        out.append(pcm)
        return out
    }

    private func discoverMediaPort() -> (UInt16, String)? {
        let ports: [UInt16] = preferredPort > 0 ? [preferredPort] : Array(49164...49170)
        for p in ports {
            let r = httpGetLoopback(port: p, path: "/api/xr_view/status", timeoutMs: 600)
            if r.status == 200, let s = String(data: r.body, encoding: .utf8), s.contains("\"media_port\"") {
                return (p, s)
            }
        }
        return nil
    }

    private func connectLoopback(port: UInt16, timeoutMs: Int) -> Int32 {
        let fd = Darwin.socket(AF_INET, SOCK_STREAM, 0)
        guard fd >= 0 else { return -1 }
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
        if rc != 0 {
            Darwin.close(fd)
            return -1
        }
        return fd
    }

    private func httpGetLoopback(port: UInt16, path: String, timeoutMs: Int) -> (status: Int, body: Data) {
        let fd = connectLoopback(port: port, timeoutMs: timeoutMs)
        guard fd >= 0 else { return (0, Data()) }
        defer { Darwin.close(fd) }
        let req = "GET \(path) HTTP/1.1\r\nHost: 127.0.0.1:\(port)\r\nConnection: close\r\n\r\n"
        guard sendAll(fd: fd, data: Data(req.utf8)) else { return (0, Data()) }
        var raw = Data()
        var buf = [UInt8](repeating: 0, count: 8192)
        while raw.count < 32 * 1024 * 1024 {
            let n = Darwin.recv(fd, &buf, buf.count, 0)
            if n <= 0 { break }
            raw.append(buf, count: n)
        }
        guard let sep = raw.range(of: Data("\r\n\r\n".utf8)) else { return (0, Data()) }
        let hdr = String(data: raw[..<sep.lowerBound], encoding: .utf8) ?? ""
        let code = hdr.split(separator: " ").dropFirst().first.flatMap { Int($0) } ?? 0
        return (code, Data(raw[sep.upperBound...]))
    }

    private func sendAll(fd: Int32, data: Data) -> Bool {
        data.withUnsafeBytes { raw in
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

    private func makeResult(id: Any, result: [String: Any]) -> String {
        serialize(["jsonrpc": "2.0", "id": id, "result": result])
    }

    private func makeError(id: Any, code: Int, message: String) -> String {
        serialize(["jsonrpc": "2.0", "id": id, "error": ["code": code, "message": message]])
    }

    private func makeToolText(_ text: String, isError: Bool) -> [String: Any] {
        ["content": [["type": "text", "text": text]], "isError": isError]
    }

    private func serialize(_ obj: [String: Any]) -> String {
        guard let d = try? JSONSerialization.data(withJSONObject: obj, options: []),
              let s = String(data: d, encoding: .utf8) else {
            return "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32603,\"message\":\"Serialization failed\"}}"
        }
        return s
    }

    private func readLineBinary() -> String? {
        var bytes: [UInt8] = []
        while true {
            let ch = fgetc(stdin)
            if ch == EOF { break }
            bytes.append(UInt8(ch))
            if ch == 0x0A { break }
            if bytes.count > 16 * 1024 * 1024 { return nil }
        }
        if bytes.isEmpty { return nil }
        return String(bytes: bytes, encoding: .utf8)
    }

    private func readExactBytes(count: Int) -> Data? {
        var buf = [UInt8](repeating: 0, count: count)
        let got = fread(&buf, 1, count, stdin)
        if got != count { return nil }
        return Data(buf)
    }

    private func writeStdout(_ data: Data) {
        data.withUnsafeBytes { raw in
            if let base = raw.baseAddress {
                _ = fwrite(base, 1, raw.count, stdout)
            }
        }
    }
}
