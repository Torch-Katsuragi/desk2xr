import Foundation
import CoreGraphics
import ApplicationServices

final class InputInjector: @unchecked Sendable {
    private static let touchSlopPt: CGFloat = 14.0
    private static let touchHoldDragMs: UInt64 = 280
    private static let touchLongPressMs: UInt64 = 550

    private enum TouchFallbackState {
        case idle
        case pending
        case scroll
        case leftDrag
        case rightClicked
    }

    private let lock = NSLock()
    private var leftDown = false
    private var rightDown = false
    private var middleDown = false
    private var touchState: TouchFallbackState = .idle
    private var touchGeneration: UInt64 = 0
    private var touchDownUptimeNs: UInt64 = 0
    private var touchStartPt: CGPoint = .zero
    private var touchPrevPt: CGPoint = .zero
    private var touchStartNormX: Float = 0
    private var touchStartNormY: Float = 0
    private var touchBounds: CGRect = .zero
    private var modifierFlags: CGEventFlags = []
    private var jisKanaToggleState = false

    func handlePacket(_ pkt: KdiPacket, displayBounds: CGRect, onRequestIdr: () -> Void) {
        switch pkt.cmd {
        case KdiCmd.requestIdr:
            onRequestIdr()
        case KdiCmd.mouseMove:
            injectMouseMove(normX: pkt.normX, normY: pkt.normY, bounds: displayBounds)
        case KdiCmd.mouseDown:
            injectMouseButton(button: pkt.buttonOrDelta, isDown: true, normX: pkt.normX, normY: pkt.normY, bounds: displayBounds)
        case KdiCmd.mouseUp:
            injectMouseButton(button: pkt.buttonOrDelta, isDown: false, normX: pkt.normX, normY: pkt.normY, bounds: displayBounds)
        case KdiCmd.mouseWheel:
            injectWheel(delta: Int32(pkt.buttonOrDelta), horizontal: false, normX: pkt.normX, normY: pkt.normY, bounds: displayBounds)
        case KdiCmd.mouseHWheel:
            injectWheel(delta: Int32(pkt.buttonOrDelta), horizontal: true, normX: pkt.normX, normY: pkt.normY, bounds: displayBounds)
        case KdiCmd.touchDown:
            let touchSlot = Int(UInt16(bitPattern: pkt.buttonOrDelta) & 0xFF)
            handleTouchDown(slot: touchSlot, normX: pkt.normX, normY: pkt.normY, bounds: displayBounds)
        case KdiCmd.touchMove:
            let touchSlot = Int(UInt16(bitPattern: pkt.buttonOrDelta) & 0xFF)
            handleTouchMove(slot: touchSlot, normX: pkt.normX, normY: pkt.normY, bounds: displayBounds)
        case KdiCmd.touchUp:
            let touchSlot = Int(UInt16(bitPattern: pkt.buttonOrDelta) & 0xFF)
            handleTouchEnd(slot: touchSlot, normX: pkt.normX, normY: pkt.normY, bounds: displayBounds, canceled: false)
        case KdiCmd.touchCancel:
            let cancelAll = pkt.buttonOrDelta < 0
            let touchSlot = cancelAll ? 0 : Int(UInt16(bitPattern: pkt.buttonOrDelta) & 0xFF)
            handleTouchEnd(slot: touchSlot, normX: pkt.normX, normY: pkt.normY, bounds: displayBounds, canceled: true)
        case KdiCmd.keyEvent:
            let raw = UInt16(bitPattern: pkt.buttonOrDelta)
            let vk = raw & 0xFF
            let isDown = (raw & 0x0100) != 0
            let sc = (pkt.normX.isFinite && pkt.normX >= 1.0 && pkt.normX <= 255.0)
                ? UInt16(pkt.normX.rounded())
                : 0
            injectKeyEvent(vk: vk, scanCode: sc, isDown: isDown)
        case KdiCmd.unicodeChar:
            let unit = UInt16(bitPattern: pkt.buttonOrDelta)
            injectUnicodeUnit(unit)
        case KdiCmd.windowFocus:
            break
        default:
            break
        }
    }

    func releaseAll() {
        lock.lock()
        let hadLeft = leftDown
        let hadRight = rightDown
        let hadMid = middleDown
        leftDown = false
        rightDown = false
        middleDown = false
        touchState = .idle
        touchGeneration &+= 1
        modifierFlags = []
        lock.unlock()

        let loc = CGEvent(source: nil)?.location ?? .zero
        if hadLeft {
            CGEvent(mouseEventSource: nil, mouseType: .leftMouseUp, mouseCursorPosition: loc, mouseButton: .left)?.post(tap: .cghidEventTap)
        }
        if hadRight {
            CGEvent(mouseEventSource: nil, mouseType: .rightMouseUp, mouseCursorPosition: loc, mouseButton: .right)?.post(tap: .cghidEventTap)
        }
        if hadMid {
            CGEvent(mouseEventSource: nil, mouseType: .otherMouseUp, mouseCursorPosition: loc, mouseButton: .center)?.post(tap: .cghidEventTap)
        }
    }

    private func pointForNorm(normX: Float, normY: Float, bounds: CGRect) -> CGPoint {
        let nx = max(0.0, min(1.0, Double(normX)))
        let ny = max(0.0, min(1.0, Double(normY)))
        let x = bounds.origin.x + nx * max(1.0, bounds.size.width - 1.0)
        let y = bounds.origin.y + ny * max(1.0, bounds.size.height - 1.0)
        return CGPoint(x: x, y: y)
    }

    func injectMouseMove(normX: Float, normY: Float, bounds: CGRect) {
        let pt = pointForNorm(normX: normX, normY: normY, bounds: bounds)
        lock.lock()
        let eventType: CGEventType
        let button: CGMouseButton
        if leftDown {
            eventType = .leftMouseDragged
            button = .left
        } else if rightDown {
            eventType = .rightMouseDragged
            button = .right
        } else if middleDown {
            eventType = .otherMouseDragged
            button = .center
        } else {
            eventType = .mouseMoved
            button = .left
        }
        let mods = modifierFlags
        lock.unlock()

        if let ev = CGEvent(mouseEventSource: nil, mouseType: eventType, mouseCursorPosition: pt, mouseButton: button) {
            ev.flags = mods
            ev.post(tap: .cghidEventTap)
        }
    }

    private func injectMouseButton(button: Int16, isDown: Bool, normX: Float, normY: Float, bounds: CGRect) {
        let pt = pointForNorm(normX: normX, normY: normY, bounds: bounds)
        let eventType: CGEventType
        let cgBtn: CGMouseButton

        lock.lock()
        if button == 2 {
            rightDown = isDown
            eventType = isDown ? .rightMouseDown : .rightMouseUp
            cgBtn = .right
        } else if button == 3 {
            middleDown = isDown
            eventType = isDown ? .otherMouseDown : .otherMouseUp
            cgBtn = .center
        } else {
            leftDown = isDown
            eventType = isDown ? .leftMouseDown : .leftMouseUp
            cgBtn = .left
        }
        let mods = modifierFlags
        lock.unlock()

        if let ev = CGEvent(mouseEventSource: nil, mouseType: eventType, mouseCursorPosition: pt, mouseButton: cgBtn) {
            ev.flags = mods
            ev.post(tap: .cghidEventTap)
        }
    }

    private func injectWheel(delta: Int32, horizontal: Bool, normX: Float, normY: Float, bounds: CGRect) {
        let pt = pointForNorm(normX: normX, normY: normY, bounds: bounds)
        if let moveEv = CGEvent(mouseEventSource: nil, mouseType: .mouseMoved, mouseCursorPosition: pt, mouseButton: .left) {
            moveEv.post(tap: .cghidEventTap)
        }
        // Windows WHEEL_DELTA is 120 per notch; scale to smooth macOS pixel/line ticks
        let scaled = Int32((Double(delta) / 120.0 * 4.0).rounded())
        let ticks = scaled != 0 ? scaled : (delta > 0 ? 1 : -1)
        let ev: CGEvent?
        if horizontal {
            ev = CGEvent(scrollWheelEvent2Source: nil, units: .line, wheelCount: 2, wheel1: 0, wheel2: -ticks, wheel3: 0)
        } else {
            ev = CGEvent(scrollWheelEvent2Source: nil, units: .line, wheelCount: 1, wheel1: ticks, wheel2: 0, wheel3: 0)
        }
        ev?.post(tap: .cghidEventTap)
    }

    private func handleTouchDown(slot: Int, normX: Float, normY: Float, bounds: CGRect) {
        guard slot == 0 else { return }
        let pt = pointForNorm(normX: normX, normY: normY, bounds: bounds)
        lock.lock()
        let hadLeftDrag = (touchState == .leftDrag)
        touchGeneration &+= 1
        let gen = touchGeneration
        touchState = .pending
        touchDownUptimeNs = DispatchTime.now().uptimeNanoseconds
        touchStartPt = pt
        touchPrevPt = pt
        touchStartNormX = normX
        touchStartNormY = normY
        touchBounds = bounds
        lock.unlock()

        if hadLeftDrag {
            injectMouseButton(button: 1, isDown: false, normX: normX, normY: normY, bounds: bounds)
        }
        injectMouseMove(normX: normX, normY: normY, bounds: bounds)

        DispatchQueue.global(qos: .userInteractive).asyncAfter(deadline: .now() + .milliseconds(Int(Self.touchLongPressMs))) { [weak self] in
            guard let self = self else { return }
            self.lock.lock()
            guard self.touchGeneration == gen && self.touchState == .pending else {
                self.lock.unlock()
                return
            }
            self.touchState = .rightClicked
            self.touchGeneration &+= 1
            let sx = self.touchStartNormX
            let sy = self.touchStartNormY
            let b = self.touchBounds
            self.lock.unlock()
            self.injectMouseButton(button: 2, isDown: true, normX: sx, normY: sy, bounds: b)
            self.injectMouseButton(button: 2, isDown: false, normX: sx, normY: sy, bounds: b)
        }
    }

    private func handleTouchMove(slot: Int, normX: Float, normY: Float, bounds: CGRect) {
        guard slot == 0 else { return }
        let pt = pointForNorm(normX: normX, normY: normY, bounds: bounds)
        let nowNs = DispatchTime.now().uptimeNanoseconds
        let slopSq: CGFloat = Self.touchSlopPt * Self.touchSlopPt

        lock.lock()
        switch touchState {
        case .idle, .rightClicked:
            lock.unlock()
            return
        case .pending:
            let dx: CGFloat = pt.x - touchStartPt.x
            let dy: CGFloat = pt.y - touchStartPt.y
            let distSq: CGFloat = dx * dx + dy * dy
            let elapsedMs: UInt64 = nowNs >= touchDownUptimeNs ? (nowNs - touchDownUptimeNs) / 1_000_000 : 0
            if elapsedMs >= Self.touchLongPressMs && distSq <= slopSq {
                touchState = .rightClicked
                touchGeneration &+= 1
                let sx = touchStartNormX
                let sy = touchStartNormY
                lock.unlock()
                injectMouseButton(button: 2, isDown: true, normX: sx, normY: sy, bounds: bounds)
                injectMouseButton(button: 2, isDown: false, normX: sx, normY: sy, bounds: bounds)
                return
            }
            if distSq > slopSq {
                if elapsedMs >= Self.touchHoldDragMs {
                    touchState = .leftDrag
                    touchGeneration &+= 1
                    let sx = touchStartNormX
                    let sy = touchStartNormY
                    lock.unlock()
                    injectMouseButton(button: 1, isDown: true, normX: sx, normY: sy, bounds: bounds)
                    injectMouseMove(normX: normX, normY: normY, bounds: bounds)
                    return
                } else {
                    touchState = .scroll
                    touchGeneration &+= 1
                    touchPrevPt = pt
                    lock.unlock()
                    return
                }
            }
            lock.unlock()
            return
        case .leftDrag:
            lock.unlock()
            injectMouseMove(normX: normX, normY: normY, bounds: bounds)
        case .scroll:
            let stepDx = Int32((pt.x - touchPrevPt.x).rounded())
            let stepDy = Int32((pt.y - touchPrevPt.y).rounded())
            if stepDx != 0 || stepDy != 0 {
                touchPrevPt = pt
            }
            lock.unlock()
            if stepDx != 0 || stepDy != 0 {
                let ev = CGEvent(scrollWheelEvent2Source: nil, units: .pixel, wheelCount: 2, wheel1: stepDy, wheel2: stepDx, wheel3: 0)
                ev?.post(tap: .cghidEventTap)
            }
        }
    }

    private func handleTouchEnd(slot: Int, normX: Float, normY: Float, bounds: CGRect, canceled: Bool) {
        guard slot == 0 else { return }
        let nowNs = DispatchTime.now().uptimeNanoseconds
        lock.lock()
        let prevState = touchState
        let elapsedMs: UInt64 = nowNs >= touchDownUptimeNs ? (nowNs - touchDownUptimeNs) / 1_000_000 : 0
        let sx = touchStartNormX
        let sy = touchStartNormY
        touchState = .idle
        touchGeneration &+= 1
        lock.unlock()

        if canceled {
            if prevState == .leftDrag {
                injectMouseButton(button: 1, isDown: false, normX: normX, normY: normY, bounds: bounds)
            }
            return
        }

        switch prevState {
        case .pending:
            let btn: Int16 = (elapsedMs >= Self.touchLongPressMs) ? 2 : 1
            injectMouseButton(button: btn, isDown: true, normX: sx, normY: sy, bounds: bounds)
            injectMouseButton(button: btn, isDown: false, normX: sx, normY: sy, bounds: bounds)
        case .leftDrag:
            injectMouseButton(button: 1, isDown: false, normX: normX, normY: normY, bounds: bounds)
        case .idle, .scroll, .rightClicked:
            break
        }
    }

    private func injectKeyEvent(vk: UInt16, scanCode: UInt16 = 0, isDown: Bool) {
        if vk == 0xF3 || vk == 0xF4 || vk == 0x19 || (scanCode == 0x29 && vk >= 0xF0) {
            guard isDown else { return }
            lock.lock()
            jisKanaToggleState.toggle()
            let keyCode: CGKeyCode = jisKanaToggleState ? 0x68 : 0x66
            let mods = modifierFlags
            lock.unlock()
            if let downEv = CGEvent(keyboardEventSource: nil, virtualKey: keyCode, keyDown: true) {
                downEv.flags = mods
                downEv.post(tap: .cghidEventTap)
            }
            if let upEv = CGEvent(keyboardEventSource: nil, virtualKey: keyCode, keyDown: false) {
                upEv.flags = mods
                upEv.post(tap: .cghidEventTap)
            }
            return
        }

        guard let keyCode = Self.mapWindowsVkToMacKeyCode(vk, scanCode: scanCode) else { return }

        lock.lock()
        switch vk {
        case 0x10, 0xA0, 0xA1: // Shift
            if isDown { modifierFlags.insert(.maskShift) } else { modifierFlags.remove(.maskShift) }
        case 0x11, 0xA2, 0xA3: // Control
            if isDown { modifierFlags.insert(.maskControl) } else { modifierFlags.remove(.maskControl) }
        case 0x12, 0xA4, 0xA5: // Alt / Option
            if isDown { modifierFlags.insert(.maskAlternate) } else { modifierFlags.remove(.maskAlternate) }
        case 0x5B, 0x5C: // Win -> Command
            if isDown { modifierFlags.insert(.maskCommand) } else { modifierFlags.remove(.maskCommand) }
        default:
            break
        }
        let mods = modifierFlags
        lock.unlock()

        if let ev = CGEvent(keyboardEventSource: nil, virtualKey: keyCode, keyDown: isDown) {
            ev.flags = mods
            ev.post(tap: .cghidEventTap)
        }
    }

    private func injectUnicodeUnit(_ unit: UInt16) {
        guard unit != 0 else { return }
        var ch: UniChar = unit
        if let down = CGEvent(keyboardEventSource: nil, virtualKey: 0, keyDown: true) {
            down.keyboardSetUnicodeString(stringLength: 1, unicodeString: &ch)
            down.post(tap: .cghidEventTap)
        }
        if let up = CGEvent(keyboardEventSource: nil, virtualKey: 0, keyDown: false) {
            up.keyboardSetUnicodeString(stringLength: 1, unicodeString: &ch)
            up.post(tap: .cghidEventTap)
        }
    }

    static func mapWindowsVkToMacKeyCode(_ vk: UInt16, scanCode: UInt16 = 0) -> CGKeyCode? {
        switch vk {
        case 0x08: return 0x33 // Backspace -> Delete
        case 0x09: return 0x30 // Tab
        case 0x0D: return 0x24 // Return
        case 0x10, 0xA0: return 0x38 // LShift
        case 0xA1: return 0x3C // RShift
        case 0x11, 0xA2: return 0x3B // LControl
        case 0xA3: return 0x3E // RControl
        case 0x12, 0xA4: return 0x3A // LOption
        case 0xA5: return 0x3D // ROption
        case 0x14: return 0x39 // CapsLock
        case 0x1B: return 0x35 // Escape
        case 0x20: return 0x31 // Space
        case 0x21: return 0x74 // PageUp
        case 0x22: return 0x79 // PageDown
        case 0x23: return 0x77 // End
        case 0x24: return 0x73 // Home
        case 0x25: return 0x7B // Left
        case 0x26: return 0x7E // Up
        case 0x27: return 0x7C // Right
        case 0x28: return 0x7D // Down
        case 0x2E: return 0x75 // Forward Delete
        case 0x5B: return 0x37 // LWin -> LCommand
        case 0x5C: return 0x36 // RWin -> RCommand

        // 0-9
        case 0x30: return 0x1D
        case 0x31: return 0x12
        case 0x32: return 0x13
        case 0x33: return 0x14
        case 0x34: return 0x15
        case 0x35: return 0x17
        case 0x36: return 0x16
        case 0x37: return 0x1A
        case 0x38: return 0x1C
        case 0x39: return 0x19

        // A-Z
        case 0x41: return 0x00 // A
        case 0x42: return 0x0B // B
        case 0x43: return 0x08 // C
        case 0x44: return 0x02 // D
        case 0x45: return 0x0E // E
        case 0x46: return 0x03 // F
        case 0x47: return 0x05 // G
        case 0x48: return 0x04 // H
        case 0x49: return 0x22 // I
        case 0x4A: return 0x26 // J
        case 0x4B: return 0x28 // K
        case 0x4C: return 0x25 // L
        case 0x4D: return 0x2E // M
        case 0x4E: return 0x2D // N
        case 0x4F: return 0x1F // O
        case 0x50: return 0x23 // P
        case 0x51: return 0x0C // Q
        case 0x52: return 0x0F // R
        case 0x53: return 0x01 // S
        case 0x54: return 0x11 // T
        case 0x55: return 0x20 // U
        case 0x56: return 0x09 // V
        case 0x57: return 0x0D // W
        case 0x58: return 0x07 // X
        case 0x59: return 0x10 // Y
        case 0x5A: return 0x06 // Z

        // Function keys
        case 0x70: return 0x7A // F1
        case 0x71: return 0x78 // F2
        case 0x72: return 0x63 // F3
        case 0x73: return 0x76 // F4
        case 0x74: return 0x60 // F5
        case 0x75: return 0x61 // F6
        case 0x76: return 0x62 // F7
        case 0x77: return 0x64 // F8
        case 0x78: return 0x65 // F9
        case 0x79: return 0x6D // F10
        case 0x7A: return 0x67 // F11
        case 0x7B: return 0x6F // F12

        // Punctuation (US layout base)
        case 0xBA: return 0x29 // ;
        case 0xBB: return 0x18 // =
        case 0xBC: return 0x2B // ,
        case 0xBD: return 0x1B // -
        case 0xBE: return 0x2F // .
        case 0xBF: return 0x2C // /
        case 0xC0: return 0x32 // `
        case 0xDB: return 0x21 // [
        case 0xDC: return (scanCode == 0x7D) ? 0x5D : 0x2A // JIS Yen vs Backslash
        case 0xDD: return 0x1E // ]
        case 0xDE: return 0x27 // '
        case 0xE2: return 0x5E // JIS Underscore (Ro)

        // Numpad
        case 0x60: return 0x52 // KP_0
        case 0x61: return 0x53 // KP_1
        case 0x62: return 0x54 // KP_2
        case 0x63: return 0x55 // KP_3
        case 0x64: return 0x56 // KP_4
        case 0x65: return 0x57 // KP_5
        case 0x66: return 0x58 // KP_6
        case 0x67: return 0x59 // KP_7
        case 0x68: return 0x5B // KP_8
        case 0x69: return 0x5C // KP_9
        case 0x6A: return 0x43 // KP_Multiply
        case 0x6B: return 0x45 // KP_Add
        case 0x6D: return 0x4E // KP_Subtract
        case 0x6E: return 0x41 // KP_Decimal
        case 0x6F: return 0x4B // KP_Divide
        case 0x90: return 0x47 // NumLock -> Clear

        // Extended / misc keys
        case 0x2D: return 0x72 // Insert / Help
        case 0x2C: return 0x69 // PrintScreen -> F13
        case 0x91: return 0x6B // ScrollLock -> F14
        case 0x13: return 0x71 // Pause -> F15
        case 0x5D: return 0x6E // ContextMenu

        // JIS Eisu / Kana / Henkan / Muhenkan
        case 0x15, 0x16, 0x1C, 0xF2: return 0x68 // JIS Kana / Henkan
        case 0x1A, 0x1D, 0xF0: return 0x66       // JIS Eisu / Muhenkan
        default: return nil
        }
    }
}
