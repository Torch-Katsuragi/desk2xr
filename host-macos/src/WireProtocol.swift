import Foundation

enum WireMagic {
    static let kdv1: UInt32 = 0x4B445631 // "KDV1"
    static let kdi1: UInt32 = 0x4B444931 // "KDI1"
    static let kui1: UInt32 = 0x4B554931 // "KUI1"
}

enum KdvFlag {
    static let keyframe: UInt16              = 1
    static let resChanged: UInt16            = 2
    static let hevc: UInt16                  = 4
    static let bit10: UInt16                 = 8
    static let hostShutdown: UInt16          = 16
    static let hostShutdownCancelled: UInt16 = 32
    static let av1: UInt16                   = 256
}

enum KdiCmd {
    static let requestIdr: UInt16   = 1
    static let mouseMove: UInt16    = 2
    static let mouseDown: UInt16    = 3
    static let mouseUp: UInt16      = 4
    static let mouseWheel: UInt16   = 5
    static let windowFocus: UInt16  = 6
    static let keyEvent: UInt16     = 7
    static let unicodeChar: UInt16  = 8
    static let mouseHWheel: UInt16  = 9
    static let touchDown: UInt16    = 10
    static let touchMove: UInt16    = 11
    static let touchUp: UInt16      = 12
    static let touchCancel: UInt16  = 13
    static let touchFlagFlush: UInt16 = 0x0100
}

struct KdvHeader {
    static let byteSize = 24
    var magic: UInt32 = WireMagic.kdv1
    var flags: UInt16
    var width: UInt16
    var height: UInt16
    var reserved: UInt16 = 0
    var ptsUs: UInt64
    var payloadLen: UInt32

    func encode() -> Data {
        var data = Data(capacity: Self.byteSize)
        func appendLE<T: FixedWidthInteger>(_ v: T) {
            var le = v.littleEndian
            withUnsafeBytes(of: &le) { data.append(contentsOf: $0) }
        }
        appendLE(magic)
        appendLE(flags)
        appendLE(width)
        appendLE(height)
        appendLE(reserved)
        appendLE(ptsUs)
        appendLE(payloadLen)
        return data
    }
}

struct KdiPacket {
    static let byteSize = 16
    var magic: UInt32
    var cmd: UInt16
    var buttonOrDelta: Int16
    var normX: Float
    var normY: Float

    static func decode(from bytes: UnsafeRawBufferPointer, offset: Int = 0) -> KdiPacket? {
        guard bytes.count >= offset + byteSize else { return nil }
        let magic = UInt32(littleEndian: bytes.loadUnaligned(fromByteOffset: offset + 0, as: UInt32.self))
        guard magic == WireMagic.kdi1 else { return nil }
        let cmd = UInt16(littleEndian: bytes.loadUnaligned(fromByteOffset: offset + 4, as: UInt16.self))
        let btn = Int16(littleEndian: bytes.loadUnaligned(fromByteOffset: offset + 6, as: Int16.self))
        let nxBits = UInt32(littleEndian: bytes.loadUnaligned(fromByteOffset: offset + 8, as: UInt32.self))
        let nyBits = UInt32(littleEndian: bytes.loadUnaligned(fromByteOffset: offset + 12, as: UInt32.self))
        return KdiPacket(
            magic: magic,
            cmd: cmd,
            buttonOrDelta: btn,
            normX: Float(bitPattern: nxBits),
            normY: Float(bitPattern: nyBits)
        )
    }
}

struct KuiPacket {
    static let byteSize = 32
    var magic: UInt32
    var sessionKey: UInt64
    var seq: UInt32
    var kdi: KdiPacket

    static func decode(from bytes: UnsafeRawBufferPointer) -> KuiPacket? {
        guard bytes.count == byteSize else { return nil }
        let magic = UInt32(littleEndian: bytes.loadUnaligned(fromByteOffset: 0, as: UInt32.self))
        guard magic == WireMagic.kui1 else { return nil }
        let key = UInt64(littleEndian: bytes.loadUnaligned(fromByteOffset: 4, as: UInt64.self))
        let seq = UInt32(littleEndian: bytes.loadUnaligned(fromByteOffset: 12, as: UInt32.self))
        guard let kdi = KdiPacket.decode(from: bytes, offset: 16) else { return nil }
        return KuiPacket(magic: magic, sessionKey: key, seq: seq, kdi: kdi)
    }
}
