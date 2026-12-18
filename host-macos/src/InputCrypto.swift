import Foundation
import CryptoKit
import CoreGraphics

enum ProtoV2 {
    static let kdv2Magic: UInt32 = 0x4B445632 // "KDV2"
    static let kde1Magic: UInt32 = 0x4B444531 // "KDE1"
    static let kue1Magic: UInt32 = 0x4B554531 // "KUE1"
    static let kde2Magic: UInt32 = 0x4B444532 // "KDE2"
    static let kue2Magic: UInt32 = 0x4B554532 // "KUE2"

    static let protoVer2: UInt8 = 2
    static let dirC2H: UInt8 = 0
    static let dirH2C: UInt8 = 1

    static let chanInput: UInt8 = 0
    static let chanFeedback: UInt8 = 1
    static let chanDeck: UInt8 = 2
    static let chanGamepad: UInt8 = 3
    static let chanControl: UInt8 = 4
    static let chanCount: Int = 5

    static let typeFeedbackMetrics: UInt16 = 1
    static let typeDeckState: UInt16 = 1
    static let typeDeckAction: UInt16 = 2

    static let maxPayload: Int = 256

    static let actEsc: UInt8 = 1
    static let actTab: UInt8 = 2
    static let actCopy: UInt8 = 3
    static let actPaste: UInt8 = 4
    static let actCut: UInt8 = 5
    static let actUndo: UInt8 = 6
    static let actRedo: UInt8 = 7
    static let actSelectAll: UInt8 = 8
    static let actAltTabStep: UInt8 = 9
    static let actAltTabDone: UInt8 = 10
    static let actSnip: UInt8 = 11
    static let actTaskView: UInt8 = 12
    static let actEnter: UInt8 = 13
    static let actBackspace: UInt8 = 14

    static func encodeKdv2Header(
        flags: UInt16,
        width: UInt16,
        height: UInt16,
        codecId: UInt8,
        abrTier: UInt8,
        frameId: UInt32,
        ptsUs: UInt64,
        hostSendTsUs: UInt64,
        payloadLen: UInt32
    ) -> Data {
        var d = Data(capacity: 36)
        func le<T: FixedWidthInteger>(_ v: T) {
            var x = v.littleEndian
            withUnsafeBytes(of: &x) { d.append(contentsOf: $0) }
        }
        le(kdv2Magic)
        le(flags)
        le(width)
        le(height)
        d.append(codecId)
        d.append(abrTier)
        le(frameId)
        le(ptsUs)
        le(hostSendTsUs)
        le(payloadLen)
        return d
    }

    static func generateNonceHex() -> String {
        var bytes = [UInt8](repeating: 0, count: 16)
        _ = SecRandomCopyBytes(kSecRandomDefault, bytes.count, &bytes)
        return bytes.map { String(format: "%02x", $0) }.joined()
    }

    static func deriveInputAes256Key(authToken: String, nonceHex: String) -> SymmetricKey? {
        guard !authToken.isEmpty, !nonceHex.isEmpty else { return nil }
        let mat = "Desk2XR-Input-AES256GCM-v1|\(authToken)|\(nonceHex)"
        let digest = SHA256.hash(data: Data(mat.utf8))
        return SymmetricKey(data: digest)
    }

    static func deriveV2ChannelKey(authToken: String, nonceHex: String, dir: UInt8, chan: UInt8) -> SymmetricKey? {
        guard !authToken.isEmpty, !nonceHex.isEmpty else { return nil }
        let saltKey = SymmetricKey(data: Data("Desk2XR-v2-Salt|\(nonceHex)".utf8))
        let prk = HMAC<SHA256>.authenticationCode(for: Data(authToken.utf8), using: saltKey)
        let prkKey = SymmetricKey(data: Data(prk))
        let info: [UInt8] = [
            UInt8(ascii: "d"), UInt8(ascii: "2"), UInt8(ascii: "x"), UInt8(ascii: "/"),
            UInt8(ascii: "v"), UInt8(ascii: "2"), UInt8(ascii: "|"),
            UInt8(ascii: "0") + (dir % 10), UInt8(ascii: "|"),
            UInt8(ascii: "0") + (chan % 10), 0x01
        ]
        let okm = HMAC<SHA256>.authenticationCode(for: Data(info), using: prkKey)
        return SymmetricKey(data: Data(okm))
    }
}

struct ReplayWindow1024 {
    private var maxSeq: UInt64 = 0
    private var bits = [UInt64](repeating: 0, count: 16)

    mutating func reset() {
        maxSeq = 0
        bits = [UInt64](repeating: 0, count: 16)
    }

    func canAccept(_ seq: UInt64) -> Bool {
        guard seq > 0 else { return false }
        if maxSeq == 0 || seq > maxSeq { return true }
        let diff = maxSeq - seq
        if diff >= 1024 { return false }
        let word = Int(diff / 64)
        let bit = diff % 64
        return ((bits[word] >> bit) & 1) == 0
    }

    @discardableResult
    mutating func markAccepted(_ seq: UInt64) -> Bool {
        guard canAccept(seq) else { return false }
        if maxSeq == 0 {
            maxSeq = seq
            bits = [UInt64](repeating: 0, count: 16)
            bits[0] = 1
            return true
        }
        if seq > maxSeq {
            let shift = seq - maxSeq
            if shift >= 1024 {
                bits = [UInt64](repeating: 0, count: 16)
            } else {
                let wordShift = Int(shift / 64)
                let bitShift = shift % 64
                for i in stride(from: 15, through: 0, by: -1) {
                    var v: UInt64 = 0
                    if i >= wordShift {
                        v = bits[i - wordShift] << bitShift
                        if bitShift > 0 && (i - wordShift - 1) >= 0 {
                            v |= bits[i - wordShift - 1] >> (64 - bitShift)
                        }
                    }
                    bits[i] = v
                }
            }
            maxSeq = seq
            bits[0] |= 1
            return true
        }
        let diff = maxSeq - seq
        bits[Int(diff / 64)] |= (1 << (diff % 64))
        return true
    }
}

final class InputAesGcmCipher {
    private let key: SymmetricKey
    private let lock = NSLock()
    private var lastTcpSeq: UInt64 = 0
    private var lastUdpSeq: UInt32 = 0

    init?(authToken: String, nonceHex: String) {
        guard let k = ProtoV2.deriveInputAes256Key(authToken: authToken, nonceHex: nonceHex) else { return nil }
        self.key = k
    }

    private static func makeTcpIv(_ seq: UInt64) -> Data {
        var iv = Data([UInt8(ascii: "T"), UInt8(ascii: "C"), UInt8(ascii: "P"), UInt8(ascii: "1")])
        var le = seq.littleEndian
        withUnsafeBytes(of: &le) { iv.append(contentsOf: $0) }
        return iv
    }

    private static func makeUdpIv(_ sessionKey: UInt64, _ seq: UInt32) -> Data {
        var iv = Data([UInt8(ascii: "U"), UInt8(ascii: "D"), UInt8(ascii: "P"), UInt8(ascii: "1")])
        var low = UInt32(truncatingIfNeeded: sessionKey).littleEndian
        var s = seq.littleEndian
        withUnsafeBytes(of: &low) { iv.append(contentsOf: $0) }
        withUnsafeBytes(of: &s) { iv.append(contentsOf: $0) }
        return iv
    }

    func encryptKde1(seq: UInt64, plain12: Data) -> Data? {
        guard seq > 0, plain12.count == 12 else { return nil }
        var aad = Data(capacity: 12)
        var m = ProtoV2.kde1Magic.littleEndian
        var s = seq.littleEndian
        withUnsafeBytes(of: &m) { aad.append(contentsOf: $0) }
        withUnsafeBytes(of: &s) { aad.append(contentsOf: $0) }
        guard let nonce = try? AES.GCM.Nonce(data: Self.makeTcpIv(seq)),
              let box = try? AES.GCM.seal(plain12, using: key, nonce: nonce, authenticating: aad) else { return nil }
        var out = Data(capacity: 40)
        out.append(aad)
        out.append(box.ciphertext)
        out.append(box.tag)
        return out
    }

    func decryptKde1(_ pkt40: Data) -> Data? {
        guard pkt40.count == 40 else { return nil }
        let magic = pkt40.withUnsafeBytes { UInt32(littleEndian: $0.loadUnaligned(fromByteOffset: 0, as: UInt32.self)) }
        let seq = pkt40.withUnsafeBytes { UInt64(littleEndian: $0.loadUnaligned(fromByteOffset: 4, as: UInt64.self)) }
        guard magic == ProtoV2.kde1Magic, seq > 0 else { return nil }
        lock.lock()
        defer { lock.unlock() }
        guard seq > lastTcpSeq else { return nil }
        let aad = pkt40.subdata(in: 0..<12)
        let ct = pkt40.subdata(in: 12..<24)
        let tag = pkt40.subdata(in: 24..<40)
        guard let nonce = try? AES.GCM.Nonce(data: Self.makeTcpIv(seq)),
              let box = try? AES.GCM.SealedBox(nonce: nonce, ciphertext: ct, tag: tag),
              let plain = try? AES.GCM.open(box, using: key, authenticating: aad),
              plain.count == 12 else { return nil }
        lastTcpSeq = seq
        return plain
    }

    func decryptKue1(_ pkt44: Data) -> (sessionKey: UInt64, plain12: Data)? {
        guard pkt44.count == 44 else { return nil }
        let magic = pkt44.withUnsafeBytes { UInt32(littleEndian: $0.loadUnaligned(fromByteOffset: 0, as: UInt32.self)) }
        let sessionKey = pkt44.withUnsafeBytes { UInt64(littleEndian: $0.loadUnaligned(fromByteOffset: 4, as: UInt64.self)) }
        let seq = pkt44.withUnsafeBytes { UInt32(littleEndian: $0.loadUnaligned(fromByteOffset: 12, as: UInt32.self)) }
        guard magic == ProtoV2.kue1Magic, seq > 0 else { return nil }
        lock.lock()
        defer { lock.unlock() }
        guard seq > lastUdpSeq else { return nil }
        let aad = pkt44.subdata(in: 0..<16)
        let ct = pkt44.subdata(in: 16..<28)
        let tag = pkt44.subdata(in: 28..<44)
        guard let nonce = try? AES.GCM.Nonce(data: Self.makeUdpIv(sessionKey, seq)),
              let box = try? AES.GCM.SealedBox(nonce: nonce, ciphertext: ct, tag: tag),
              let plain = try? AES.GCM.open(box, using: key, authenticating: aad),
              plain.count == 12 else { return nil }
        lastUdpSeq = seq
        return (sessionKey, plain)
    }
}

struct Kde2Header {
    var magic: UInt32
    var ver: UInt8
    var chan: UInt8
    var type: UInt16
    var payloadLen: UInt16
    var flags: UInt16
    var seq: UInt64

    static func parse(_ data: Data) -> Kde2Header? {
        guard data.count >= 20 else { return nil }
        return data.withUnsafeBytes { raw in
            Kde2Header(
                magic: UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 0, as: UInt32.self)),
                ver: raw[4],
                chan: raw[5],
                type: UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 6, as: UInt16.self)),
                payloadLen: UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 8, as: UInt16.self)),
                flags: UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 10, as: UInt16.self)),
                seq: UInt64(littleEndian: raw.loadUnaligned(fromByteOffset: 12, as: UInt64.self))
            )
        }
    }

    func encode() -> Data {
        var d = Data(capacity: 20)
        func le<T: FixedWidthInteger>(_ v: T) {
            var x = v.littleEndian
            withUnsafeBytes(of: &x) { d.append(contentsOf: $0) }
        }
        le(magic); d.append(ver); d.append(chan); le(type); le(payloadLen); le(flags); le(seq)
        return d
    }
}

struct Kue2Header {
    var magic: UInt32
    var sessionKey: UInt64
    var ver: UInt8
    var chan: UInt8
    var type: UInt16
    var payloadLen: UInt16
    var flags: UInt16
    var seq: UInt32

    static func parse(_ data: Data) -> Kue2Header? {
        guard data.count >= 24 else { return nil }
        return data.withUnsafeBytes { raw in
            Kue2Header(
                magic: UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 0, as: UInt32.self)),
                sessionKey: UInt64(littleEndian: raw.loadUnaligned(fromByteOffset: 4, as: UInt64.self)),
                ver: raw[12],
                chan: raw[13],
                type: UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 14, as: UInt16.self)),
                payloadLen: UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 16, as: UInt16.self)),
                flags: UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 18, as: UInt16.self)),
                seq: UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 20, as: UInt32.self))
            )
        }
    }

    func encode() -> Data {
        var d = Data(capacity: 24)
        func le<T: FixedWidthInteger>(_ v: T) {
            var x = v.littleEndian
            withUnsafeBytes(of: &x) { d.append(contentsOf: $0) }
        }
        le(magic); le(sessionKey); d.append(ver); d.append(chan); le(type); le(payloadLen); le(flags); le(seq)
        return d
    }
}

final class V2ChannelCipher {
    private let key: SymmetricKey
    private let dir: UInt8
    private let chan: UInt8
    private let lock = NSLock()
    private var lastTcpSeq: UInt64 = 0
    private var udpReplay = ReplayWindow1024()

    init(key: SymmetricKey, dir: UInt8, chan: UInt8) {
        self.key = key
        self.dir = dir
        self.chan = chan
    }

    func encryptKde2(type: UInt16, flags: UInt16, seq: UInt64, plain: Data) -> Data? {
        guard seq > 0, plain.count <= ProtoV2.maxPayload else { return nil }
        let hdr = Kde2Header(
            magic: ProtoV2.kde2Magic, ver: ProtoV2.protoVer2, chan: chan,
            type: type, payloadLen: UInt16(plain.count), flags: flags, seq: seq
        )
        let aad = hdr.encode()
        var iv = Data([UInt8(ascii: "K"), UInt8(ascii: "2"), dir, chan])
        var s = seq.littleEndian
        withUnsafeBytes(of: &s) { iv.append(contentsOf: $0) }
        guard let nonce = try? AES.GCM.Nonce(data: iv),
              let box = try? AES.GCM.seal(plain, using: key, nonce: nonce, authenticating: aad) else { return nil }
        var out = Data(capacity: 20 + plain.count + 16)
        out.append(aad)
        out.append(box.ciphertext)
        out.append(box.tag)
        return out
    }

    func decryptKde2(hdr: Kde2Header, hdrRaw: Data, ct: Data, tag: Data) -> Data? {
        guard hdr.magic == ProtoV2.kde2Magic, hdr.ver == ProtoV2.protoVer2, hdr.chan == chan,
              hdr.seq > 0, Int(hdr.payloadLen) <= ProtoV2.maxPayload,
              hdrRaw.count == 20, ct.count == Int(hdr.payloadLen), tag.count == 16 else { return nil }
        lock.lock()
        defer { lock.unlock() }
        guard hdr.seq > lastTcpSeq else { return nil }
        var iv = Data([UInt8(ascii: "K"), UInt8(ascii: "2"), dir, chan])
        var s = hdr.seq.littleEndian
        withUnsafeBytes(of: &s) { iv.append(contentsOf: $0) }
        guard let nonce = try? AES.GCM.Nonce(data: iv),
              let box = try? AES.GCM.SealedBox(nonce: nonce, ciphertext: ct, tag: tag),
              let plain = try? AES.GCM.open(box, using: key, authenticating: hdrRaw) else { return nil }
        lastTcpSeq = hdr.seq
        return plain
    }

    func encryptKue2(sessionKey: UInt64, type: UInt16, flags: UInt16, seq: UInt32, plain: Data) -> Data? {
        guard seq > 0, sessionKey > 0, plain.count <= ProtoV2.maxPayload else { return nil }
        let hdr = Kue2Header(
            magic: ProtoV2.kue2Magic, sessionKey: sessionKey, ver: ProtoV2.protoVer2, chan: chan,
            type: type, payloadLen: UInt16(plain.count), flags: flags, seq: seq
        )
        let aad = hdr.encode()
        var iv = Data([UInt8(ascii: "U"), UInt8(ascii: "2"), dir, chan])
        var low = UInt32(truncatingIfNeeded: sessionKey).littleEndian
        var s = seq.littleEndian
        withUnsafeBytes(of: &low) { iv.append(contentsOf: $0) }
        withUnsafeBytes(of: &s) { iv.append(contentsOf: $0) }
        guard let nonce = try? AES.GCM.Nonce(data: iv),
              let box = try? AES.GCM.seal(plain, using: key, nonce: nonce, authenticating: aad) else { return nil }
        var out = Data(capacity: 24 + plain.count + 16)
        out.append(aad)
        out.append(box.ciphertext)
        out.append(box.tag)
        return out
    }

    func decryptKue2(hdr: Kue2Header, hdrRaw: Data, ct: Data, tag: Data) -> Data? {
        guard hdr.magic == ProtoV2.kue2Magic, hdr.ver == ProtoV2.protoVer2, hdr.chan == chan,
              hdr.seq > 0, hdr.sessionKey > 0, Int(hdr.payloadLen) <= ProtoV2.maxPayload,
              hdrRaw.count == 24, ct.count == Int(hdr.payloadLen), tag.count == 16 else { return nil }
        lock.lock()
        defer { lock.unlock() }
        guard udpReplay.canAccept(UInt64(hdr.seq)) else { return nil }
        var iv = Data([UInt8(ascii: "U"), UInt8(ascii: "2"), dir, chan])
        var low = UInt32(truncatingIfNeeded: hdr.sessionKey).littleEndian
        var s = hdr.seq.littleEndian
        withUnsafeBytes(of: &low) { iv.append(contentsOf: $0) }
        withUnsafeBytes(of: &s) { iv.append(contentsOf: $0) }
        guard let nonce = try? AES.GCM.Nonce(data: iv),
              let box = try? AES.GCM.SealedBox(nonce: nonce, ciphertext: ct, tag: tag),
              let plain = try? AES.GCM.open(box, using: key, authenticating: hdrRaw) else { return nil }
        udpReplay.markAccepted(UInt64(hdr.seq))
        return plain
    }
}

final class V2SessionCiphers {
    private let channels: [V2ChannelCipher]

    init?(authToken: String, nonceHex: String, dir: UInt8) {
        var list: [V2ChannelCipher] = []
        for ch in 0..<ProtoV2.chanCount {
            guard let k = ProtoV2.deriveV2ChannelKey(authToken: authToken, nonceHex: nonceHex, dir: dir, chan: UInt8(ch)) else {
                return nil
            }
            list.append(V2ChannelCipher(key: k, dir: dir, chan: UInt8(ch)))
        }
        self.channels = list
    }

    func channel(_ ch: UInt8) -> V2ChannelCipher? {
        let idx = Int(ch)
        guard idx >= 0, idx < channels.count else { return nil }
        return channels[idx]
    }
}

struct D2xFeedbackPayload {
    var highestFrameId: UInt32
    var rxBytesDelta: UInt32
    var rxFramesDelta: UInt16
    var decodeAvgUsDiv10: UInt16
    var owdSlopeUsPerS: Int32
    var decodeQueueDepth: UInt16
    var clientFlags: UInt16
    var intervalMs: UInt32

    static func parse(_ data: Data) -> D2xFeedbackPayload? {
        guard data.count == 24 else { return nil }
        return data.withUnsafeBytes { raw in
            D2xFeedbackPayload(
                highestFrameId: UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 0, as: UInt32.self)),
                rxBytesDelta: UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 4, as: UInt32.self)),
                rxFramesDelta: UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 8, as: UInt16.self)),
                decodeAvgUsDiv10: UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 10, as: UInt16.self)),
                owdSlopeUsPerS: Int32(littleEndian: raw.loadUnaligned(fromByteOffset: 12, as: Int32.self)),
                decodeQueueDepth: UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 16, as: UInt16.self)),
                clientFlags: UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 18, as: UInt16.self)),
                intervalMs: UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 20, as: UInt32.self))
            )
        }
    }
}

final class StreamAbrController {
    private let lock = NSLock()
    private let minBps: Int
    private let maxBps: Int
    private var currentBps: Int
    private(set) var tier: UInt8
    private var stableTicks: Int = 0

    init(initialBps: Int, isUsb: Bool, isTailscale: Bool) {
        self.maxBps = max(initialBps, 2_000_000)
        self.minBps = isUsb ? 4_000_000 : 1_500_000
        self.currentBps = initialBps
        self.tier = isUsb ? 0 : (isTailscale ? 2 : 1)
    }

    func onFeedback(_ fb: D2xFeedbackPayload) -> Int? {
        lock.lock()
        defer { lock.unlock() }
        let congested = fb.owdSlopeUsPerS > 4000 || fb.decodeQueueDepth >= 4
        if congested {
            stableTicks = 0
            let next = max(minBps, Int(Double(currentBps) * 0.80))
            if abs(next - currentBps) >= 300_000 {
                currentBps = next
                return currentBps
            }
            return nil
        }
        stableTicks += 1
        if stableTicks >= 4 && currentBps < maxBps {
            stableTicks = 0
            let next = min(maxBps, Int(Double(currentBps) * 1.12))
            if abs(next - currentBps) >= 300_000 {
                currentBps = next
                return currentBps
            }
        }
        return nil
    }
}

enum DeckActionRunner {
    private static func tapKey(_ keyCode: CGKeyCode, flags: CGEventFlags = []) {
        guard let src = CGEventSource(stateID: .hidSystemState),
              let down = CGEvent(keyboardEventSource: src, virtualKey: keyCode, keyDown: true),
              let up = CGEvent(keyboardEventSource: src, virtualKey: keyCode, keyDown: false) else { return }
        down.flags = flags
        up.flags = flags
        down.post(tap: .cghidEventTap)
        up.post(tap: .cghidEventTap)
    }

    static func execute(actionId: UInt8) {
        switch actionId {
        case ProtoV2.actEsc:        tapKey(53)
        case ProtoV2.actTab:        tapKey(48)
        case ProtoV2.actCopy:       tapKey(8, flags: .maskCommand)           // Cmd+C
        case ProtoV2.actPaste:      tapKey(9, flags: .maskCommand)           // Cmd+V
        case ProtoV2.actCut:        tapKey(7, flags: .maskCommand)           // Cmd+X
        case ProtoV2.actUndo:       tapKey(6, flags: .maskCommand)           // Cmd+Z
        case ProtoV2.actRedo:       tapKey(6, flags: [.maskCommand, .maskShift]) // Cmd+Shift+Z
        case ProtoV2.actSelectAll:  tapKey(0, flags: .maskCommand)           // Cmd+A
        case ProtoV2.actAltTabStep: tapKey(48, flags: .maskCommand)          // Cmd+Tab
        case ProtoV2.actAltTabDone: break
        case ProtoV2.actSnip:       tapKey(21, flags: [.maskCommand, .maskShift]) // Cmd+Shift+4
        case ProtoV2.actTaskView:   tapKey(126, flags: .maskControl)         // Ctrl+Up (Mission Control)
        case ProtoV2.actEnter:      tapKey(36)
        case ProtoV2.actBackspace:  tapKey(51)
        default: break
        }
    }
}
