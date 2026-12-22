import Foundation
import Darwin
import CoreGraphics

final class UdpSessionTarget: @unchecked Sendable {
    let key: UInt64
    let authToken: String
    let input: InputInjector
    let v1Cipher: InputAesGcmCipher?
    let v2Ciphers: V2SessionCiphers?
    let onFeedback: ((D2xFeedbackPayload) -> Void)?
    let onDeckAction: ((UInt8) -> Void)?
    let onForceKeyframe: (() -> Void)?
    let onWindowFocus: ((Bool) -> Void)?
    let onUserInput: (() -> Void)?
    let boundsProvider: (() -> CGRect)?

    private let lock = NSLock()
    private var bounds: CGRect
    private var lastSeq: UInt32 = 0
    private var alive: Bool = true

    init(
        key: UInt64,
        authToken: String = "",
        bounds: CGRect,
        input: InputInjector,
        v1Cipher: InputAesGcmCipher? = nil,
        v2Ciphers: V2SessionCiphers? = nil,
        onFeedback: ((D2xFeedbackPayload) -> Void)? = nil,
        onDeckAction: ((UInt8) -> Void)? = nil,
        onForceKeyframe: (() -> Void)? = nil,
        onWindowFocus: ((Bool) -> Void)? = nil,
        onUserInput: (() -> Void)? = nil,
        boundsProvider: (() -> CGRect)? = nil
    ) {
        self.key = key
        self.authToken = authToken
        self.bounds = bounds
        self.input = input
        self.v1Cipher = v1Cipher
        self.v2Ciphers = v2Ciphers
        self.onFeedback = onFeedback
        self.onDeckAction = onDeckAction
        self.onForceKeyframe = onForceKeyframe
        self.onWindowFocus = onWindowFocus
        self.onUserInput = onUserInput
        self.boundsProvider = boundsProvider
    }

    func updateBounds(_ r: CGRect) {
        lock.lock()
        bounds = r
        lock.unlock()
    }

    func markDead() {
        lock.lock()
        alive = false
        lock.unlock()
    }

    func isAlive() -> Bool {
        lock.lock()
        defer { lock.unlock() }
        return alive
    }

    func currentBounds() -> CGRect {
        if let provider = boundsProvider {
            let live = provider()
            if live.width > 0 && live.height > 0 {
                lock.lock()
                bounds = live
                lock.unlock()
                return live
            }
        }
        lock.lock()
        defer { lock.unlock() }
        return bounds
    }

    func handleMouseMove(seq: UInt32, normX: Float, normY: Float) {
        lock.lock()
        guard alive else {
            lock.unlock()
            return
        }
        if lastSeq != 0 && Int32(bitPattern: seq &- lastSeq) <= 0 {
            lock.unlock()
            return
        }
        lastSeq = seq
        let fallbackBounds = bounds
        lock.unlock()
        let b: CGRect
        if let provider = boundsProvider {
            let live = provider()
            b = (live.width > 0 && live.height > 0) ? live : fallbackBounds
        } else {
            b = fallbackBounds
        }
        onUserInput?()
        input.injectMouseMove(normX: normX, normY: normY, bounds: b)
    }

    func handlePlainKdi12(_ plain12: Data) {
        guard plain12.count == 12, isAlive() else { return }
        let pkt = plain12.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> KdiPacket in
            let cmd = UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 0, as: UInt16.self))
            let btn = Int16(littleEndian: raw.loadUnaligned(fromByteOffset: 2, as: Int16.self))
            let nxBits = UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 4, as: UInt32.self))
            let nyBits = UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 8, as: UInt32.self))
            return KdiPacket(magic: WireMagic.kdi1, cmd: cmd, buttonOrDelta: btn, normX: Float(bitPattern: nxBits), normY: Float(bitPattern: nyBits))
        }
        if pkt.cmd == KdiCmd.windowFocus {
            onWindowFocus?(pkt.buttonOrDelta != 0)
            return
        }
        if pkt.cmd != KdiCmd.requestIdr {
            onUserInput?()
        }
        let b = currentBounds()
        if pkt.cmd == KdiCmd.mouseMove {
            input.injectMouseMove(normX: pkt.normX, normY: pkt.normY, bounds: b)
        } else {
            input.handlePacket(pkt, displayBounds: b) {
                self.onForceKeyframe?()
            }
        }
    }

    func handleV2Plain(chan: UInt8, type: UInt8, plain: Data) {
        guard isAlive() else { return }
        if chan == ProtoV2.chanInput && plain.count == 12 {
            handlePlainKdi12(plain)
        } else if chan == ProtoV2.chanFeedback &&
                  type == ProtoV2.typeFeedbackMetrics,
                  let fb = D2xFeedbackPayload.parse(plain) {
            onFeedback?(fb)
        } else if chan == ProtoV2.chanDeck && plain.count == 8 {
            if type == ProtoV2.typeDeckAction {
                onDeckAction?(plain[2])
            }
        }
    }
}

final class DiscoveryService: NSObject, NetServiceDelegate, @unchecked Sendable {
    private let tcpPort: UInt16
    private let udpPort: UInt16
    private var netService: NetService?
    private var udpFd: Int32 = -1
    private var running = false
    private let lock = NSLock()
    private var udpTargets: [UInt64: UdpSessionTarget] = [:]

    init(tcpPort: UInt16, udpPort: UInt16 = DESK2XR_DEFAULT_UDP_PORT) {
        self.tcpPort = tcpPort
        self.udpPort = udpPort
        super.init()
    }

    func registerUdpTarget(_ target: UdpSessionTarget) {
        lock.lock()
        udpTargets[target.key] = target
        lock.unlock()
    }

    func findUdpTarget(key: UInt64) -> UdpSessionTarget? {
        lock.lock()
        defer { lock.unlock() }
        return udpTargets[key]
    }

    func unregisterUdpTarget(key: UInt64) {
        lock.lock()
        udpTargets[key]?.markDead()
        udpTargets.removeValue(forKey: key)
        lock.unlock()
    }

    func start() {
        startBonjour()
        startUdpLoop()
    }

    func stop() {
        lock.lock()
        running = false
        let fd = udpFd
        udpFd = -1
        udpTargets.removeAll()
        lock.unlock()
        if fd >= 0 { Darwin.close(fd) }
        DispatchQueue.main.async {
            self.netService?.stop()
            self.netService = nil
        }
    }

    private func startBonjour() {
        DispatchQueue.main.async {
            let cfg = ConfigStore.shared.snapshot().config
            let svc = NetService(domain: "local.", type: "_desk2xr._tcp.", name: cfg.server_name, port: Int32(self.tcpPort))
            svc.delegate = self
            let txt: [String: Data] = [
                "id": Data(cfg.host_id.utf8),
                "ver": Data(DESK2XR_HOST_VERSION.utf8),
                "port": Data("\(self.tcpPort)".utf8),
                "os": Data("macos".utf8)
            ]
            svc.setTXTRecord(NetService.data(fromTXTRecord: txt))
            svc.publish()
            self.netService = svc
            HostLogger.shared.info("[bonjour] Publishing _desk2xr._tcp. name=\"\(cfg.server_name)\" port=\(self.tcpPort)")
        }
    }

    private func startUdpLoop() {
        let fd = Darwin.socket(AF_INET, SOCK_DGRAM, 0)
        guard fd >= 0 else {
            HostLogger.shared.err("[udp] socket() failed")
            return
        }
        var yes: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, socklen_t(MemoryLayout<Int32>.size))
        setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &yes, socklen_t(MemoryLayout<Int32>.size))
        setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, socklen_t(MemoryLayout<Int32>.size))

        var addr = sockaddr_in()
        addr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_addr.s_addr = INADDR_ANY.bigEndian
        addr.sin_port = udpPort.bigEndian

        let bindRc = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        if bindRc != 0 {
            HostLogger.shared.err("[udp] bind port \(udpPort) failed (errno=\(errno))")
            Darwin.close(fd)
            return
        }

        var tv = timeval(tv_sec: 2, tv_usec: 0)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))

        var mreq = ip_mreq()
        inet_pton(AF_INET, "239.255.75.68", &mreq.imr_multiaddr)
        mreq.imr_interface.s_addr = INADDR_ANY.bigEndian
        setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, socklen_t(MemoryLayout<ip_mreq>.size))

        lock.lock()
        udpFd = fd
        running = true
        lock.unlock()

        DispatchQueue.global(qos: .userInteractive).async { [weak self] in
            guard let self = self else { return }
            var buf = [UInt8](repeating: 0, count: 1024)
            while true {
                self.lock.lock()
                let isRun = self.running
                self.lock.unlock()
                if !isRun { break }

                var from = sockaddr_in()
                var fromLen = socklen_t(MemoryLayout<sockaddr_in>.size)
                let n = withUnsafeMutablePointer(to: &from) { fromPtr in
                    fromPtr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sa in
                        buf.withUnsafeMutableBytes { rawBuf in
                            Darwin.recvfrom(fd, rawBuf.baseAddress, rawBuf.count - 1, 0, sa, &fromLen)
                        }
                    }
                }
                if n <= 0 { continue }

                if n >= 4 {
                    let magic = buf.withUnsafeBytes { UInt32(littleEndian: $0.loadUnaligned(fromByteOffset: 0, as: UInt32.self)) }

                    // KUE2 (Proto v2 encrypted UDP: 24B hdr + payload + 16B tag)
                    if magic == ProtoV2.kue2Magic && n >= 40 {
                        let pktData = Data(buf[0..<n])
                        if let u2h = Kue2Header.parse(pktData),
                           n == 24 + Int(u2h.payloadLen) + 16 {
                            self.lock.lock()
                            let target = self.udpTargets[u2h.sessionKey]
                            self.lock.unlock()
                            if let target = target, target.isAlive(),
                               let ch = target.v2Ciphers?.channel(u2h.chan) {
                                let hdrRaw = pktData.subdata(in: 0..<24)
                                let ct = pktData.subdata(in: 24..<(24 + Int(u2h.payloadLen)))
                                let tag = pktData.subdata(in: (24 + Int(u2h.payloadLen))..<(24 + Int(u2h.payloadLen) + 16))
                                if let plain = ch.decryptKue2(hdr: u2h, hdrRaw: hdrRaw, ct: ct, tag: tag) {
                                    if u2h.chan == ProtoV2.chanInput && plain.count == 12 {
                                        let cmd = plain.withUnsafeBytes { UInt16(littleEndian: $0.loadUnaligned(fromByteOffset: 0, as: UInt16.self)) }
                                        if cmd == 0 {
                                            let ack = Array("KUI1OK".utf8)
                                            _ = withUnsafePointer(to: &from) { fromPtr in
                                                fromPtr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sa in
                                                    Darwin.sendto(fd, ack, ack.count, 0, sa, fromLen)
                                                }
                                            }
                                        } else {
                                            target.handlePlainKdi12(plain)
                                        }
                                    } else {
                                        target.handleV2Plain(chan: u2h.chan, type: UInt8(truncatingIfNeeded: u2h.type), plain: plain)
                                    }
                                }
                            }
                        }
                        continue
                    }

                    // KUE1 (Proto v1 encrypted UDP: 44B)
                    if magic == ProtoV2.kue1Magic && n == 44 {
                        let pktData = Data(buf[0..<44])
                        let sk = pktData.withUnsafeBytes { UInt64(littleEndian: $0.loadUnaligned(fromByteOffset: 4, as: UInt64.self)) }
                        self.lock.lock()
                        let target = self.udpTargets[sk]
                        self.lock.unlock()
                        if let target = target, target.isAlive(),
                           let res = target.v1Cipher?.decryptKue1(pktData) {
                            let cmd = res.plain12.withUnsafeBytes { UInt16(littleEndian: $0.loadUnaligned(fromByteOffset: 0, as: UInt16.self)) }
                            if cmd == 0 {
                                let ack = Array("KUI1OK".utf8)
                                _ = withUnsafePointer(to: &from) { fromPtr in
                                    fromPtr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sa in
                                        Darwin.sendto(fd, ack, ack.count, 0, sa, fromLen)
                                    }
                                }
                            } else {
                                target.handlePlainKdi12(res.plain12)
                            }
                        }
                        continue
                    }
                }

                // KUI1 (plaintext UDP: 32B)
                if n == KuiPacket.byteSize {
                    let parsed = buf.withUnsafeBytes { KuiPacket.decode(from: UnsafeRawBufferPointer(rebasing: $0[0..<KuiPacket.byteSize])) }
                    if let kui = parsed {
                        self.lock.lock()
                        let target = self.udpTargets[kui.sessionKey]
                        self.lock.unlock()
                        if let target = target, target.v1Cipher == nil {
                            if kui.kdi.cmd == 0 {
                                let ack = Array("KUI1OK".utf8)
                                _ = withUnsafePointer(to: &from) { fromPtr in
                                    fromPtr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sa in
                                        Darwin.sendto(fd, ack, ack.count, 0, sa, fromLen)
                                    }
                                }
                            } else if kui.kdi.cmd == KdiCmd.mouseMove {
                                target.handleMouseMove(seq: kui.seq, normX: kui.kdi.normX, normY: kui.kdi.normY)
                            }
                        }
                        continue
                    }
                }

                if let text = String(bytes: buf[0..<n], encoding: .utf8), text.contains("DESK2XR_DISCOVER") {
                    let cfg = ConfigStore.shared.snapshot().config
                    let addrs = getLocalIPv4Addresses()
                    let reply = "{\"id\":\"\(jsonEscape(cfg.host_id))\"," +
                                "\"name\":\"\(jsonEscape(cfg.server_name))\"," +
                                "\"port\":\(self.tcpPort)," +
                                "\"version\":\"\(DESK2XR_HOST_VERSION)\"," +
                                "\"addresses\":\(ipv4ListToJson(addrs))}"
                    let replyBytes = Array(reply.utf8)
                    _ = withUnsafePointer(to: &from) { fromPtr in
                        fromPtr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sa in
                            Darwin.sendto(fd, replyBytes, replyBytes.count, 0, sa, fromLen)
                        }
                    }
                }
            }
        }
    }
}
