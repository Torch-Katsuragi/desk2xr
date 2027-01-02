import Foundation
import CoreGraphics
import AppKit

enum KdkWire {
    static let magic: UInt32 = 0x4B444B31 // "KDK1"

    static let cmdHeartbeat: UInt16      = 1
    static let cmdCommitText: UInt16     = 2
    static let cmdComposingText: UInt16  = 3
    static let cmdKeyAction: UInt16      = 4
    static let cmdHostStopped: UInt16    = 5
    static let cmdClientStop: UInt16     = 6
    static let cmdSetPcClipboard: UInt16 = 7
    static let cmdEditorState: UInt16    = 8
    static let cmdBridgeCaps: UInt16     = 9

    static let editorFlagActive: UInt16       = 0x0001
    static let editorFlagExternalWin: UInt16  = 0x0002
    static let editorFlagRemoteStream: UInt16 = 0x0004

    static let modShift: UInt16 = 0x0100
    static let modCtrl: UInt16  = 0x0200
    static let modAlt: UInt16   = 0x0400

    static let actBackspace: UInt16 = 1
    static let actDelete: UInt16    = 2
    static let actEnter: UInt16     = 3
    static let actTab: UInt16       = 4
    static let actEscape: UInt16    = 5
    static let actLeft: UInt16      = 6
    static let actRight: UInt16     = 7
    static let actUp: UInt16        = 8
    static let actDown: UInt16      = 9
    static let actHome: UInt16      = 10
    static let actEnd: UInt16       = 11
    static let actPageUp: UInt16    = 12
    static let actPageDown: UInt16  = 13
    static let actSelectAll: UInt16 = 20
    static let actCut: UInt16       = 21
    static let actCopy: UInt16      = 22
    static let actPaste: UInt16     = 23
    static let actUndo: UInt16      = 24
    static let actRedo: UInt16      = 25

    static func encodePacket(cmd: UInt16, arg1: UInt16 = 0, payload: Data = Data()) -> Data {
        let clipped = payload.prefix(65536)
        var d = Data(capacity: 12 + clipped.count)
        func le<T: FixedWidthInteger>(_ v: T) {
            var x = v.littleEndian
            withUnsafeBytes(of: &x) { d.append(contentsOf: $0) }
        }
        le(magic)
        le(cmd)
        le(arg1)
        le(UInt32(clipped.count))
        d.append(clipped)
        return d
    }

    static func parseHeader(_ data: Data) -> (cmd: UInt16, arg1: UInt16, payloadLen: UInt32)? {
        guard data.count >= 12 else { return nil }
        return data.withUnsafeBytes { raw in
            let m = UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 0, as: UInt32.self))
            guard m == magic else { return nil }
            let cmd = UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 4, as: UInt16.self))
            let arg1 = UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: 6, as: UInt16.self))
            let plen = UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 8, as: UInt32.self))
            return (cmd, arg1, plen)
        }
    }
}

final class KbBridgeSession: @unchecked Sendable {
    private let fd: Int32
    private let clientIp: String
    private let sendLock = NSLock()
    private let stateLock = NSLock()
    private var alive = true
    private var captureActive = false
    private var eventTap: CFMachPort?
    private var tapRunLoop: CFRunLoop?

    init(fd: Int32, clientIp: String) {
        self.fd = fd
        self.clientIp = clientIp
    }

    func stop() {
        stateLock.lock()
        let wasAlive = alive
        alive = false
        captureActive = false
        let rl = tapRunLoop
        stateLock.unlock()
        if wasAlive {
            _ = sendPacket(cmd: KdkWire.cmdHostStopped)
            if let rl = rl { CFRunLoopStop(rl) }
            Darwin.shutdown(fd, SHUT_RDWR)
        }
    }

    private func sendAll(_ data: Data) -> Bool {
        sendLock.lock()
        defer { sendLock.unlock() }
        return data.withUnsafeBytes { raw -> Bool in
            guard let base = raw.baseAddress else { return true }
            var sent = 0
            while sent < data.count {
                let n = Darwin.send(fd, base.advanced(by: sent), data.count - sent, 0)
                if n <= 0 { return false }
                sent += n
            }
            return true
        }
    }

    @discardableResult
    private func sendPacket(cmd: UInt16, arg1: UInt16 = 0, payload: Data = Data()) -> Bool {
        sendAll(KdkWire.encodePacket(cmd: cmd, arg1: arg1, payload: payload))
    }

    private func recvExact(_ count: Int) -> Data? {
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

    func run() {
        var noDelay: Int32 = 1
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &noDelay, socklen_t(MemoryLayout<Int32>.size))

        let okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-kb\r\nCache-Control: no-cache\r\n\r\n"
        guard sendAll(Data(okHdr.utf8)) else { return }

        HostLogger.shared.info("[kb_bridge] START (\(clientIp))")
        _ = sendPacket(cmd: KdkWire.cmdBridgeCaps, arg1: 0)

        let hb = DispatchSource.makeTimerSource(queue: DispatchQueue.global(qos: .utility))
        hb.schedule(deadline: .now() + 4.0, repeating: 4.0)
        hb.setEventHandler { [weak self] in
            guard let self = self else { return }
            self.stateLock.lock()
            let ok = self.alive
            self.stateLock.unlock()
            if !ok { return }
            if !self.sendPacket(cmd: KdkWire.cmdHeartbeat) {
                self.stop()
            }
        }
        hb.resume()

        // Start CGEventTap thread if Input Control permission is granted
        let tapThread = Thread { [weak self] in
            self?.runEventTapLoop()
        }
        tapThread.qualityOfService = .userInteractive
        tapThread.start()

        // Read incoming KDK1 control packets from XR client
        while true {
            stateLock.lock()
            let isAlive = alive
            stateLock.unlock()
            if !isAlive { break }

            guard let hdrData = recvExact(12),
                  let hdr = KdkWire.parseHeader(hdrData),
                  hdr.payloadLen <= 65536 else {
                break
            }
            let payload: Data
            if hdr.payloadLen > 0 {
                guard let p = recvExact(Int(hdr.payloadLen)) else { break }
                payload = p
            } else {
                payload = Data()
            }

            switch hdr.cmd {
            case KdkWire.cmdClientStop:
                stop()
                break
            case KdkWire.cmdEditorState:
                let active = (hdr.arg1 & KdkWire.editorFlagActive) != 0
                let remoteStream = (hdr.arg1 & KdkWire.editorFlagRemoteStream) != 0
                stateLock.lock()
                captureActive = active && !remoteStream
                stateLock.unlock()
            case KdkWire.cmdSetPcClipboard:
                if let text = String(data: payload, encoding: .utf8), !text.isEmpty {
                    _ = ClipboardSyncManager.shared.writeUtf8Text(text, doPaste: false)
                }
            default:
                break
            }
        }

        hb.cancel()
        stop()
        HostLogger.shared.info("[kb_bridge] END (\(clientIp))")
    }

    private func runEventTapLoop() {
        guard AXIsProcessTrusted() else { return }
        let mask = CGEventMask(1 << CGEventType.keyDown.rawValue)
        let refcon = Unmanaged.passUnretained(self).toOpaque()
        guard let tap = CGEvent.tapCreate(
            tap: .cghidEventTap,
            place: .headInsertEventTap,
            options: .defaultTap,
            eventsOfInterest: mask,
            callback: { _, type, event, userInfo in
                guard let userInfo = userInfo else { return Unmanaged.passUnretained(event) }
                let session = Unmanaged<KbBridgeSession>.fromOpaque(userInfo).takeUnretainedValue()
                return session.handleTapEvent(type: type, event: event)
            },
            userInfo: refcon
        ) else {
            HostLogger.shared.warn("[kb_bridge] CGEvent.tapCreate failed")
            return
        }

        let src = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, tap, 0)
        let rl = CFRunLoopGetCurrent()
        stateLock.lock()
        eventTap = tap
        tapRunLoop = rl
        let shouldRun = alive
        stateLock.unlock()

        if shouldRun {
            CFRunLoopAddSource(rl, src, .commonModes)
            CGEvent.tapEnable(tap: tap, enable: true)
            CFRunLoopRun()
            CGEvent.tapEnable(tap: tap, enable: false)
            CFRunLoopRemoveSource(rl, src, .commonModes)
        }
        CFMachPortInvalidate(tap)
    }

    private func handleTapEvent(type: CGEventType, event: CGEvent) -> Unmanaged<CGEvent>? {
        if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput {
            stateLock.lock()
            let t = eventTap
            let ok = alive
            stateLock.unlock()
            if ok, let t = t { CGEvent.tapEnable(tap: t, enable: true) }
            return Unmanaged.passUnretained(event)
        }
        guard type == .keyDown else { return Unmanaged.passUnretained(event) }

        stateLock.lock()
        let active = alive && captureActive
        stateLock.unlock()
        guard active else { return Unmanaged.passUnretained(event) }

        let keyCode = UInt16(event.getIntegerValueField(.keyboardEventKeycode))
        let flags = event.flags

        // Leave the blackout hotkey to the system so it works while keys are captured
        if BlackoutHotKey.matches(keyCode: keyCode, flags: flags) {
            return Unmanaged.passUnretained(event)
        }

        // Emergency escape: Cmd+Shift+Esc releases capture immediately
        if keyCode == 53 && flags.contains(.maskCommand) && flags.contains(.maskShift) {
            stateLock.lock()
            captureActive = false
            stateLock.unlock()
            return nil
        }

        var modMask: UInt16 = 0
        if flags.contains(.maskShift) { modMask |= KdkWire.modShift }
        if flags.contains(.maskControl) || flags.contains(.maskCommand) { modMask |= KdkWire.modCtrl }
        if flags.contains(.maskAlternate) { modMask |= KdkWire.modAlt }

        // Shortcut actions (Cmd/Ctrl + A/C/V/X/Z/Y)
        if flags.contains(.maskCommand) || flags.contains(.maskControl) {
            var act: UInt16 = 0
            switch keyCode {
            case 0: act = KdkWire.actSelectAll // A
            case 7: act = KdkWire.actCut       // X
            case 8: act = KdkWire.actCopy      // C
            case 9: act = KdkWire.actPaste     // V
            case 6: act = flags.contains(.maskShift) ? KdkWire.actRedo : KdkWire.actUndo // Z
            case 16: act = KdkWire.actRedo     // Y
            default: break
            }
            if act != 0 {
                _ = sendPacket(cmd: KdkWire.cmdKeyAction, arg1: act)
                return nil
            }
        }

        // Special navigation/editing keys
        var special: UInt16 = 0
        switch keyCode {
        case 51: special = KdkWire.actBackspace
        case 117: special = KdkWire.actDelete
        case 36, 76: special = KdkWire.actEnter
        case 48: special = KdkWire.actTab
        case 53: special = KdkWire.actEscape
        case 123: special = KdkWire.actLeft
        case 124: special = KdkWire.actRight
        case 126: special = KdkWire.actUp
        case 125: special = KdkWire.actDown
        case 115: special = KdkWire.actHome
        case 119: special = KdkWire.actEnd
        case 116: special = KdkWire.actPageUp
        case 121: special = KdkWire.actPageDown
        default: break
        }
        if special != 0 {
            _ = sendPacket(cmd: KdkWire.cmdKeyAction, arg1: special | modMask)
            return nil
        }

        // Unicode character commit
        var chars = [UniChar](repeating: 0, count: 8)
        var actualLen: Int = 0
        event.keyboardGetUnicodeString(maxStringLength: chars.count, actualStringLength: &actualLen, unicodeString: &chars)
        if actualLen > 0 {
            let str = String(utf16CodeUnits: chars, count: actualLen)
            if !str.isEmpty {
                _ = sendPacket(cmd: KdkWire.cmdCommitText, payload: Data(str.utf8))
                return nil
            }
        }
        return Unmanaged.passUnretained(event)
    }
}
