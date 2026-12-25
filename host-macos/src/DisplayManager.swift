import Foundation
import CoreGraphics
import AppKit
import ImageIO
import UniformTypeIdentifiers
import ScreenCaptureKit

struct MacWindowInfo {
    var id: String
    var windowID: CGWindowID
    var pid: Int32 = 0
    var title: String
    var processName: String
    var x: Int
    var y: Int
    var width: Int
    var height: Int
}

struct MacMonitorInfo {
    var id: String
    var displayID: CGDirectDisplayID
    var name: String
    var device: String
    var x: Int
    var y: Int
    var width: Int
    var height: Int
    var logicalWidth: Int
    var logicalHeight: Int
    var pixelWidth: Int
    var pixelHeight: Int
    var refreshHz: Int
    var dpiPercent: Int
    var isPrimary: Bool
    var isVirtual: Bool
}

final class DisplayManager: @unchecked Sendable {
    static let shared = DisplayManager()
    private let lock = NSLock()
    private var virtualDisplays: [D2XVirtualDisplay] = []
    private var displayChangeListeners: [UUID: (CGDirectDisplayID) -> Void] = [:]
    private var nextVirtualSerial: UInt32 = 100
    private var arOnlyMode: Bool = false
    private var blackoutEnabled: Bool = false
    private var blackoutWindows: [NSWindow] = []
    private var savedPhysicalMainId: CGDirectDisplayID = 0
    private var virtualCountBeforeAr: Int = 0

    private init() {}

    var isVddAvailable: Bool {
        D2XVirtualDisplay.isAvailable()
    }

    func addDisplayChangeListener(_ fn: @escaping (CGDirectDisplayID) -> Void) -> UUID {
        let id = UUID()
        lock.lock()
        displayChangeListeners[id] = fn
        lock.unlock()
        return id
    }

    func removeDisplayChangeListener(_ id: UUID) {
        lock.lock()
        displayChangeListeners.removeValue(forKey: id)
        lock.unlock()
    }

    private func notifyDisplayChanged(_ displayID: CGDirectDisplayID) {
        lock.lock()
        let listeners = Array(displayChangeListeners.values)
        lock.unlock()
        for fn in listeners {
            fn(displayID)
        }
    }

    func virtualTargetResolution(displayID: CGDirectDisplayID) -> (width: Int, height: Int)? {
        lock.lock()
        defer { lock.unlock() }
        guard let vd = virtualDisplays.first(where: { $0.displayID == displayID }) else {
            return nil
        }
        return (Int(vd.width), Int(vd.height))
    }

    func enumerateMonitors() -> [MacMonitorInfo] {
        lock.lock()
        var virtualById: [CGDirectDisplayID: (w: Int, h: Int, dpi: Int)] = [:]
        for vd in virtualDisplays {
            virtualById[vd.displayID] = (Int(vd.width), Int(vd.height), Int(vd.dpiPercent))
        }
        lock.unlock()

        var count: UInt32 = 0
        CGGetActiveDisplayList(0, nil, &count)
        guard count > 0 else { return [] }
        var ids = [CGDirectDisplayID](repeating: 0, count: Int(count))
        CGGetActiveDisplayList(count, &ids, &count)

        let screensById: [CGDirectDisplayID: NSScreen] = {
            var map: [CGDirectDisplayID: NSScreen] = [:]
            for scr in NSScreen.screens {
                if let num = scr.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber {
                    map[CGDirectDisplayID(num.uint32Value)] = scr
                }
            }
            return map
        }()

        var monitors: [MacMonitorInfo] = []
        for (idx, did) in ids.enumerated() {
            let bounds = CGDisplayBounds(did)
            let mode = CGDisplayCopyDisplayMode(did)
            let pxW = mode?.pixelWidth ?? Int(bounds.width)
            let pxH = mode?.pixelHeight ?? Int(bounds.height)
            let ptW = max(1, Int(bounds.width.rounded()))
            let ptH = max(1, Int(bounds.height.rounded()))
            let rawHz = mode?.refreshRate ?? 60.0
            let hz = rawHz > 1.0 ? Int(rawHz.rounded()) : 60
            let scale = ptW > 0 ? Double(pxW) / Double(ptW) : 1.0
            let isMain = CGDisplayIsMain(did) != 0
            let vInfo = virtualById[did]
            let isVirt = (vInfo != nil)
            let repW = vInfo?.w ?? pxW
            let repH = vInfo?.h ?? pxH
            let dpiPct = vInfo?.dpi ?? max(100, Int((scale * 100.0).rounded()))
            let scrName = screensById[did]?.localizedName ?? (isVirt ? "Desk2XR Virtual \(idx + 1)" : "Display \(idx + 1)")
            monitors.append(MacMonitorInfo(
                id: "display_\(did)",
                displayID: did,
                name: scrName,
                device: "CGDisplay-\(did)",
                x: Int(bounds.origin.x.rounded()),
                y: Int(bounds.origin.y.rounded()),
                width: repW,
                height: repH,
                logicalWidth: ptW,
                logicalHeight: ptH,
                pixelWidth: pxW,
                pixelHeight: pxH,
                refreshHz: hz,
                dpiPercent: dpiPct,
                isPrimary: isMain,
                isVirtual: isVirt
            ))
        }
        return monitors
    }

    func enumerateWindows() -> [MacWindowInfo] {
        guard let list = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements], kCGNullWindowID) as? [[String: Any]] else {
            return []
        }
        let myPid = ProcessInfo.processInfo.processIdentifier
        var result: [MacWindowInfo] = []
        for info in list {
            let layer = (info[kCGWindowLayer as String] as? Int) ?? 0
            if layer != 0 { continue }
            let pid = (info[kCGWindowOwnerPID as String] as? Int32) ?? 0
            guard let wid = info[kCGWindowNumber as String] as? UInt32 else { continue }
            let owner = (info[kCGWindowOwnerName as String] as? String) ?? ""
            let name = (info[kCGWindowName as String] as? String) ?? ""
            if pid == myPid && !name.contains("AURA") { continue }
            if owner == "Window Server" || owner == "Dock" || owner == "Control Center" { continue }
            guard let bDict = info[kCGWindowBounds as String] as? [String: Any],
                  let rect = CGRect(dictionaryRepresentation: bDict as CFDictionary) else { continue }
            if rect.width < 120 || rect.height < 80 { continue }
            let title = name.isEmpty ? owner : name
            if title.isEmpty { continue }
            result.append(MacWindowInfo(
                id: "win_\(wid)",
                windowID: CGWindowID(wid),
                pid: pid,
                title: title,
                processName: owner,
                x: Int(rect.origin.x.rounded()),
                y: Int(rect.origin.y.rounded()),
                width: Int(rect.size.width.rounded()),
                height: Int(rect.size.height.rounded())
            ))
            if result.count >= 40 { break }
        }
        return result
    }

    func resolveWindow(id: String) -> MacWindowInfo? {
        let clean = id.hasPrefix("win_") ? String(id.dropFirst(4)) : id
        guard let wid = UInt32(clean) else { return nil }
        return enumerateWindows().first(where: { $0.windowID == wid })
    }

    func windowBounds(windowID: CGWindowID) -> CGRect? {
        guard let list = CGWindowListCopyWindowInfo([.optionIncludingWindow], windowID) as? [[String: Any]],
              let first = list.first,
              let bDict = first[kCGWindowBounds as String] as? [String: Any],
              let rect = CGRect(dictionaryRepresentation: bDict as CFDictionary) else {
            return nil
        }
        return rect
    }

    func captureWindowThumbnailJpeg(windowID: CGWindowID, maxW: Int) async -> Data? {
        guard CGPreflightScreenCaptureAccess() else { return nil }
        do {
            let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
            guard let scWin = content.windows.first(where: { $0.windowID == windowID }) else { return nil }
            let filter = SCContentFilter(desktopIndependentWindow: scWin)
            let cfg = SCStreamConfiguration()
            let aspect = Double(scWin.frame.height) / max(1.0, Double(scWin.frame.width))
            let targetW = max(160, min(640, maxW > 0 ? maxW : 320))
            let targetH = max(90, Int((Double(targetW) * aspect).rounded()))
            cfg.width = targetW
            cfg.height = targetH
            cfg.showsCursor = false
            let cgImg = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: cfg)
            let data = NSMutableData()
            guard let dest = CGImageDestinationCreateWithData(data as CFMutableData, UTType.jpeg.identifier as CFString, 1, nil) else {
                return nil
            }
            let opts: [CFString: Any] = [kCGImageDestinationLossyCompressionQuality: 0.72]
            CGImageDestinationAddImage(dest, cgImg, opts as CFDictionary)
            guard CGImageDestinationFinalize(dest) else { return nil }
            return data as Data
        } catch {
            return nil
        }
    }

    func resolveDisplay(id: String) -> MacMonitorInfo? {
        let mons = enumerateMonitors()
        if let exact = mons.first(where: { $0.id == id || $0.device == id || String($0.displayID) == id }) {
            return exact
        }
        if let idx = Int(id), idx >= 0, idx < mons.count {
            return mons[idx]
        }
        return mons.first(where: { $0.isPrimary }) ?? mons.first
    }

    var isArOnlyMode: Bool {
        lock.lock()
        defer { lock.unlock() }
        return arOnlyMode
    }

    var isBlackoutEnabled: Bool {
        lock.lock()
        defer { lock.unlock() }
        return blackoutEnabled
    }

    func sourcesJson() -> String {
        let allMons = enumerateMonitors()
        let ar = isArOnlyMode
        let mons = ar ? allMons.filter { $0.isVirtual } : allMons
        let items = mons.map { m in
            "{" +
            "\"id\":\"\(jsonEscape(m.id))\"," +
            "\"name\":\"\(jsonEscape(m.name))\"," +
            "\"device\":\"\(jsonEscape(m.device))\"," +
            "\"x\":\(m.x)," +
            "\"y\":\(m.y)," +
            "\"width\":\(m.width)," +
            "\"height\":\(m.height)," +
            "\"refresh_hz\":\(m.refreshHz)," +
            "\"dpi_percent\":\(m.dpiPercent)," +
            "\"is_primary\":\(m.isPrimary ? "true" : "false")," +
            "\"is_virtual\":\(m.isVirtual ? "true" : "false")" +
            "}"
        }.joined(separator: ",")
        let wins = enumerateWindows()
        let winItems = wins.map { w in
            "{" +
            "\"id\":\"\(jsonEscape(w.id))\"," +
            "\"title\":\"\(jsonEscape(w.title))\"," +
            "\"process\":\"\(jsonEscape(w.processName))\"," +
            "\"x\":\(w.x),\"y\":\(w.y),\"width\":\(w.width),\"height\":\(w.height)," +
            "\"minimized\":false,\"resizable\":true" +
            "}"
        }.joined(separator: ",")
        return "{\"monitors\":[\(items)],\"windows\":[\(winItems)]}" 
    }

    func stateJson() -> String {
        let mons = enumerateMonitors()
        let virt = mons.filter { $0.isVirtual }.count
        let physReal = mons.count - virt
        let ar = isArOnlyMode && virt > 0
        let physReported = ar ? 0 : physReal
        let bo = isBlackoutEnabled && !ar && physReal > 0
        return "{\"ok\":true,\"vdd_available\":\(isVddAvailable ? "true" : "false")," +
               "\"ar_only_mode\":\(ar ? "true" : "false"),\"physical_blackout\":\(bo ? "true" : "false")," +
               "\"virtual_count\":\(virt),\"physical_active_count\":\(physReported)}"
    }

    func addVirtualMonitor(width: Int, height: Int, hz: Int, dpi: Int = 0) -> (id: String?, error: String?) {
        guard isVddAvailable else { return (nil, "vdd_unavailable") }
        lock.lock()
        defer { lock.unlock() }
        if virtualDisplays.count >= 4 {
            return (nil, "max_virtual_monitors_reached")
        }
        let w = UInt32(max(640, min(4096, ((width > 0 ? width : 2560) + 1) & ~1)))
        let h = UInt32(max(480, min(2560, ((height > 0 ? height : 1600) + 1) & ~1)))
        let rate = Double(hz > 0 ? hz : 72)
        let effDpi = UInt32(dpi > 0 ? max(100, min(250, dpi)) : 150)
        let name = "Desk2XR Virtual \(virtualDisplays.count + 1)"

        var created: D2XVirtualDisplay? = nil
        for _ in 0..<8 {
            let serial = nextVirtualSerial
            nextVirtualSerial += 1
            if let candidate = D2XVirtualDisplay(name: name, width: w, height: h, refreshRate: rate, dpiPercent: effDpi, serialNo: serial) {
                created = candidate
                break
            }
        }
        guard let vd = created else {
            return (nil, "virtual_display_create_failed")
        }
        virtualDisplays.append(vd)
        HostLogger.shared.info("[display] Added virtual display id=display_\(vd.displayID) \(w)x\(h)@\(Int(rate))Hz dpi=\(vd.dpiPercent)% (pt=\(vd.logicalWidth)x\(vd.logicalHeight))")
        return ("display_\(vd.displayID)", nil)
    }

    func removeVirtualMonitor(id: String?) -> Bool {
        lock.lock()
        defer { lock.unlock() }
        if let id = id, !id.isEmpty {
            if let idx = virtualDisplays.firstIndex(where: { "display_\($0.displayID)" == id || String($0.displayID) == id }) {
                let vd = virtualDisplays.remove(at: idx)
                vd.invalidate()
                HostLogger.shared.info("[display] Removed virtual display \(id)")
                return true
            }
            return false
        }
        if let last = virtualDisplays.popLast() {
            last.invalidate()
            HostLogger.shared.info("[display] Removed last virtual display")
            return true
        }
        return false
    }

    func setVirtualCount(_ count: Int, width: Int, height: Int, hz: Int, dpi: Int = 0) {
        let target = max(0, min(4, count))
        while true {
            lock.lock()
            let cur = virtualDisplays.count
            lock.unlock()
            if cur < target {
                let res = addVirtualMonitor(width: width, height: height, hz: hz, dpi: dpi)
                if res.id == nil { break }
            } else if cur > target {
                if !removeVirtualMonitor(id: nil) { break }
            } else {
                break
            }
        }
    }

    private func retileArOnlyOriginsIfActive() {
        guard isArOnlyMode else { return }
        let monsNow = enumerateMonitors()
        let virts = monsNow.filter { $0.isVirtual }
        let phys = monsNow.filter { !$0.isVirtual }
        guard !virts.isEmpty else { return }
        var cfg: CGDisplayConfigRef?
        if CGBeginDisplayConfiguration(&cfg) == .success, let cfgRef = cfg {
            var xOff: Int32 = 0
            for v in virts {
                CGConfigureDisplayOrigin(cfgRef, v.displayID, xOff, 0)
                xOff += Int32(v.logicalWidth)
            }
            var pxOff: Int32 = xOff
            for p in phys {
                CGConfigureDisplayOrigin(cfgRef, p.displayID, pxOff, 0)
                pxOff += Int32(p.logicalWidth)
            }
            _ = CGCompleteDisplayConfiguration(cfgRef, .forSession)
        }
    }

    func updateVirtualResolution(id: String, width: Int, height: Int, hz: Int, dpi: Int = 0) -> Bool {
        var changedDid: CGDirectDisplayID = 0
        var ok = false
        lock.lock()
        if let vd = virtualDisplays.first(where: { "display_\($0.displayID)" == id || String($0.displayID) == id }) {
            let w = UInt32(max(640, min(4096, (width + 1) & ~1)))
            let h = UInt32(max(480, min(2560, (height + 1) & ~1)))
            let rate = Double(hz > 0 ? hz : Int(vd.refreshRate))
            let effDpi = dpi > 0 ? UInt32(max(100, min(250, dpi))) : vd.dpiPercent
            ok = vd.updateModeWidth(w, height: h, refreshRate: rate, dpiPercent: effDpi)
            if ok {
                changedDid = vd.displayID
                HostLogger.shared.info("[display] Updated virtual display id=display_\(vd.displayID) \(w)x\(h)@\(Int(rate))Hz dpi=\(vd.dpiPercent)% (pt=\(vd.logicalWidth)x\(vd.logicalHeight))")
            }
        }
        lock.unlock()
        if ok && changedDid != 0 {
            retileArOnlyOriginsIfActive()
            notifyDisplayChanged(changedDid)
        }
        return ok
    }

    func setDpi(id: String, dpi: Int) -> Bool {
        var changedDid: CGDirectDisplayID = 0
        var ok = false
        lock.lock()
        if let vd = virtualDisplays.first(where: { "display_\($0.displayID)" == id || String($0.displayID) == id }) {
            let effDpi = UInt32(max(100, min(250, dpi)))
            ok = vd.updateModeWidth(vd.width, height: vd.height, refreshRate: vd.refreshRate, dpiPercent: effDpi)
            if ok {
                changedDid = vd.displayID
                HostLogger.shared.info("[display] Set virtual display DPI id=display_\(vd.displayID) \(vd.width)x\(vd.height) dpi=\(vd.dpiPercent)% (pt=\(vd.logicalWidth)x\(vd.logicalHeight))")
            }
        }
        lock.unlock()
        if ok && changedDid != 0 {
            retileArOnlyOriginsIfActive()
            notifyDisplayChanged(changedDid)
        }
        return ok
    }

    func adaptAspect(id: String, ratioMilli: Int, areaKpix: Int) -> (ok: Bool, w: Int, h: Int, hz: Int, changed: Bool) {
        var changedDid: CGDirectDisplayID = 0
        lock.lock()
        guard let vd = virtualDisplays.first(where: { "display_\($0.displayID)" == id || String($0.displayID) == id }) else {
            lock.unlock()
            return (false, 0, 0, 60, false)
        }
        let ratio = max(0.35, min(3.65, Double(ratioMilli) / 1000.0))
        let area = max(480_000.0, min(8_847_360.0, Double(areaKpix) * 1000.0))
        var targetW = Int((sqrt(area * ratio)).rounded())
        var targetH = Int((sqrt(area / ratio)).rounded())
        if targetW > 4096 {
            let s = 4096.0 / Double(targetW)
            targetW = 4096
            targetH = Int((Double(targetH) * s).rounded())
        }
        if targetH > 2560 {
            let s = 2560.0 / Double(targetH)
            targetH = 2560
            targetW = Int((Double(targetW) * s).rounded())
        }
        targetW = max(640, (targetW + 1) & ~1)
        targetH = max(480, (targetH + 1) & ~1)
        let curW = Int(vd.width)
        let curH = Int(vd.height)
        let hz = Int(vd.refreshRate.rounded())
        if abs(targetW - curW) <= 16 && abs(targetH - curH) <= 16 {
            lock.unlock()
            return (true, curW, curH, hz, false)
        }
        let ok = vd.updateModeWidth(UInt32(targetW), height: UInt32(targetH), refreshRate: vd.refreshRate, dpiPercent: vd.dpiPercent)
        if ok {
            changedDid = vd.displayID
            HostLogger.shared.info("[display] adaptAspect \(id) -> \(targetW)x\(targetH)@\(hz)Hz dpi=\(vd.dpiPercent)%")
        }
        lock.unlock()
        if ok && changedDid != 0 {
            retileArOnlyOriginsIfActive()
            notifyDisplayChanged(changedDid)
        }
        return (ok, targetW, targetH, hz, ok)
    }

    func setLayout(entries: [(id: String, x: Int, y: Int)]) -> Bool {
        let mons = enumerateMonitors()
        var cfg: CGDisplayConfigRef?
        guard CGBeginDisplayConfiguration(&cfg) == .success, let cfgRef = cfg else {
            return false
        }
        var appliedAny = false
        for e in entries {
            if let m = mons.first(where: { $0.id == e.id || $0.device == e.id || String($0.displayID) == e.id }) {
                if CGConfigureDisplayOrigin(cfgRef, m.displayID, Int32(e.x), Int32(e.y)) == .success {
                    appliedAny = true
                }
            }
        }
        if !appliedAny {
            CGCancelDisplayConfiguration(cfgRef)
            return false
        }
        let rc = CGCompleteDisplayConfiguration(cfgRef, .forSession)
        if rc == .success {
            HostLogger.shared.info("[display] Applied layout for \(entries.count) displays")
            return true
        }
        return false
    }

    func setBlackout(_ enabled: Bool) -> (ok: Bool, error: String?) {
        let physScreens = physicalScreens()
        if enabled && physScreens.isEmpty {
            return (false, "no_physical_monitors")
        }
        lock.lock()
        blackoutEnabled = enabled
        let shouldShow = enabled || arOnlyMode
        lock.unlock()
        updateBlackoutOverlays(show: shouldShow)
        HostLogger.shared.info("[display] blackout enabled=\(enabled)")
        return (true, nil)
    }

    func setArOnlyMode(_ arOnly: Bool, virtualCount: Int, width: Int, height: Int, hz: Int, dpi: Int) -> (ok: Bool, error: String?) {
        if arOnly {
            guard isVddAvailable else { return (false, "vdd_unavailable") }
            let monsBefore = enumerateMonitors()
            lock.lock()
            if !arOnlyMode {
                virtualCountBeforeAr = virtualDisplays.count
                savedPhysicalMainId = monsBefore.first(where: { !$0.isVirtual && $0.isPrimary })?.displayID
                    ?? monsBefore.first(where: { !$0.isVirtual })?.displayID ?? 0
            }
            lock.unlock()

            let wantCount = max(1, min(4, virtualCount > 0 ? virtualCount : 1))
            let reqW = width > 0 ? width : 2560
            let reqH = height > 0 ? height : 1600
            let reqHz = hz > 0 ? hz : 72
            let reqDpi = dpi > 0 ? dpi : 150
            setVirtualCount(wantCount, width: reqW, height: reqH, hz: reqHz, dpi: reqDpi)
            if width > 0 && height > 0 {
                lock.lock()
                let vids = virtualDisplays.map { "display_\($0.displayID)" }
                lock.unlock()
                for vid in vids {
                    _ = updateVirtualResolution(id: vid, width: reqW, height: reqH, hz: reqHz, dpi: reqDpi)
                }
            } else if dpi > 0 {
                lock.lock()
                let vids = virtualDisplays.map { "display_\($0.displayID)" }
                lock.unlock()
                for vid in vids { _ = setDpi(id: vid, dpi: dpi) }
            }
            usleep(200_000)

            // Make first virtual display primary at (0,0) and shift physical monitors aside
            let monsNow = enumerateMonitors()
            let virts = monsNow.filter { $0.isVirtual }
            let phys = monsNow.filter { !$0.isVirtual }
            if !virts.isEmpty {
                var cfg: CGDisplayConfigRef?
                if CGBeginDisplayConfiguration(&cfg) == .success, let cfgRef = cfg {
                    var xOff: Int32 = 0
                    for v in virts {
                        CGConfigureDisplayOrigin(cfgRef, v.displayID, xOff, 0)
                        xOff += Int32(v.logicalWidth)
                    }
                    // Place physical monitors to the RIGHT (never below) so macOS keeps the bottom Dock on the primary virtual display
                    var pxOff: Int32 = xOff
                    for p in phys {
                        CGConfigureDisplayOrigin(cfgRef, p.displayID, pxOff, 0)
                        pxOff += Int32(p.logicalWidth)
                    }
                    _ = CGCompleteDisplayConfiguration(cfgRef, .forSession)
                }
            }

            lock.lock()
            arOnlyMode = true
            lock.unlock()
            updateBlackoutOverlays(show: true)
            DispatchQueue.global(qos: .utility).async {
                usleep(250_000)
                let p = Process()
                p.executableURL = URL(fileURLWithPath: "/usr/bin/killall")
                p.arguments = ["Dock"]
                try? p.run()
            }
            HostLogger.shared.info("[display] Entered AR-Only mode (virtual_count=\(virts.count))")
            return (true, nil)
        } else {
            lock.lock()
            let restoreMain = savedPhysicalMainId
            let prevVirtCount = virtualCountBeforeAr
            let keepBlackout = blackoutEnabled
            arOnlyMode = false
            lock.unlock()

            updateBlackoutOverlays(show: keepBlackout)

            // Restore physical monitor to origin (0,0)
            let monsNow = enumerateMonitors()
            let phys = monsNow.filter { !$0.isVirtual }
            if let mainPhys = phys.first(where: { $0.displayID == restoreMain }) ?? phys.first {
                var cfg: CGDisplayConfigRef?
                if CGBeginDisplayConfiguration(&cfg) == .success, let cfgRef = cfg {
                    CGConfigureDisplayOrigin(cfgRef, mainPhys.displayID, 0, 0)
                    var xOff: Int32 = Int32(mainPhys.logicalWidth)
                    for m in monsNow where m.displayID != mainPhys.displayID {
                        CGConfigureDisplayOrigin(cfgRef, m.displayID, xOff, 0)
                        xOff += Int32(m.logicalWidth)
                    }
                    _ = CGCompleteDisplayConfiguration(cfgRef, .forSession)
                }
            }
            if prevVirtCount == 0 {
                setVirtualCount(0, width: 1920, height: 1080, hz: 60)
                usleep(300_000)
            }
            DispatchQueue.global(qos: .utility).async {
                usleep(250_000)
                let p = Process()
                p.executableURL = URL(fileURLWithPath: "/usr/bin/killall")
                p.arguments = ["Dock"]
                try? p.run()
            }
            HostLogger.shared.info("[display] Exited AR-Only mode")
            return (true, nil)
        }
    }

    func restoreOnExit() {
        if isArOnlyMode {
            _ = setArOnlyMode(false, virtualCount: 0, width: 0, height: 0, hz: 0, dpi: 0)
        }
        updateBlackoutOverlays(show: false)
    }

    func lockWorkstation() -> Bool {
        typealias LockFn = @convention(c) () -> Void
        let loginPath = "/System/Library/PrivateFrameworks/login.framework/Versions/Current/login"
        if let handle = dlopen(loginPath, RTLD_LAZY),
           let sym = dlsym(handle, "SACLockScreenImmediate") {
            let fn = unsafeBitCast(sym, to: LockFn.self)
            fn()
            HostLogger.shared.info("[security] Locked macOS session via SACLockScreenImmediate")
            return true
        }
        let src = CGEventSource(stateID: .combinedSessionState)
        if let down = CGEvent(keyboardEventSource: src, virtualKey: 0x0C, keyDown: true),
           let up = CGEvent(keyboardEventSource: src, virtualKey: 0x0C, keyDown: false) {
            down.flags = [.maskCommand, .maskControl]
            up.flags = [.maskCommand, .maskControl]
            down.post(tap: .cghidEventTap)
            up.post(tap: .cghidEventTap)
            HostLogger.shared.info("[security] Sent Ctrl+Cmd+Q lock chord on macOS")
            return true
        }
        return false
    }

    private func physicalScreens() -> [NSScreen] {
        lock.lock()
        let virtualIDs = Set(virtualDisplays.map { $0.displayID })
        lock.unlock()
        return NSScreen.screens.filter { scr in
            if let num = scr.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber {
                return !virtualIDs.contains(CGDirectDisplayID(num.uint32Value))
            }
            return true
        }
    }

    private func updateBlackoutOverlays(show: Bool) {
        DispatchQueue.main.async {
            for w in self.blackoutWindows {
                w.orderOut(nil)
            }
            self.blackoutWindows.removeAll()
            guard show else { return }
            let screens = self.physicalScreens()
            for scr in screens {
                let win = NSWindow(
                    contentRect: scr.frame,
                    styleMask: [.borderless],
                    backing: .buffered,
                    defer: false
                )
                win.setFrame(scr.frame, display: true)
                win.backgroundColor = .black
                win.isOpaque = true
                win.hasShadow = false
                win.ignoresMouseEvents = true
                win.level = NSWindow.Level(rawValue: Int(CGWindowLevelForKey(.screenSaverWindow)))
                win.collectionBehavior = [.canJoinAllSpaces, .stationary, .ignoresCycle]
                win.sharingType = .none // Excluded from ScreenCaptureKit!
                win.orderFrontRegardless()
                self.blackoutWindows.append(win)
            }
        }
    }

    func captureThumbnailJpeg(displayID: CGDirectDisplayID, maxW: Int) async -> Data? {
        guard CGPreflightScreenCaptureAccess() else { return nil }
        do {
            let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
            guard let scDisplay = content.displays.first(where: { $0.displayID == displayID }) else {
                return nil
            }
            let filter = SCContentFilter(display: scDisplay, excludingWindows: [])
            let cfg = SCStreamConfiguration()
            let aspect = Double(scDisplay.height) / max(1.0, Double(scDisplay.width))
            let targetW = max(160, min(640, maxW > 0 ? maxW : 320))
            let targetH = max(90, Int((Double(targetW) * aspect).rounded()))
            cfg.width = targetW
            cfg.height = targetH
            cfg.showsCursor = false
            let cgImg = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: cfg)
            let data = NSMutableData()
            guard let dest = CGImageDestinationCreateWithData(data as CFMutableData, UTType.jpeg.identifier as CFString, 1, nil) else {
                return nil
            }
            let opts: [CFString: Any] = [kCGImageDestinationLossyCompressionQuality: 0.72]
            CGImageDestinationAddImage(dest, cgImg, opts as CFDictionary)
            guard CGImageDestinationFinalize(dest) else { return nil }
            return data as Data
        } catch {
            return nil
        }
    }

    func captureWindowIconPng(id: String, sizePx: Int) -> Data? {
        guard let win = resolveWindow(id: id),
              let app = NSRunningApplication(processIdentifier: win.pid),
              let icon = app.icon else {
            return nil
        }
        let targetPx = max(32, min(128, sizePx))
        guard let rep = NSBitmapImageRep(
            bitmapDataPlanes: nil,
            pixelsWide: targetPx,
            pixelsHigh: targetPx,
            bitsPerSample: 8,
            samplesPerPixel: 4,
            hasAlpha: true,
            isPlanar: false,
            colorSpaceName: .deviceRGB,
            bytesPerRow: 0,
            bitsPerPixel: 0
        ) else {
            return nil
        }
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
        icon.draw(in: NSRect(x: 0, y: 0, width: targetPx, height: targetPx), from: .zero, operation: .sourceOver, fraction: 1.0)
        NSGraphicsContext.restoreGraphicsState()
        return rep.representation(using: .png, properties: [:])
    }

    func resizeWindow(id: String, width: Int, height: Int) -> (ok: Bool, appliedW: Int, appliedH: Int, changed: Bool, resizable: Bool, error: String) {
        guard let win = resolveWindow(id: id) else {
            return (false, 0, 0, false, false, "window_not_found")
        }
        guard AXIsProcessTrusted() else {
            return (true, win.width, win.height, false, false, "")
        }
        let axApp = AXUIElementCreateApplication(win.pid)
        var winListRef: CFTypeRef?
        guard AXUIElementCopyAttributeValue(axApp, kAXWindowsAttribute as CFString, &winListRef) == .success,
              let axWins = winListRef as? [AXUIElement] else {
            return (true, win.width, win.height, false, false, "")
        }
        let targetW = max(320, min(3840, width))
        let targetH = max(240, min(2160, height))
        var bestWin: AXUIElement?
        var bestScore = Double.greatestFiniteMagnitude
        for w in axWins {
            var posRef: CFTypeRef?
            var sizeRef: CFTypeRef?
            guard AXUIElementCopyAttributeValue(w, kAXPositionAttribute as CFString, &posRef) == .success,
                  AXUIElementCopyAttributeValue(w, kAXSizeAttribute as CFString, &sizeRef) == .success,
                  let pVal = posRef, let sVal = sizeRef,
                  CFGetTypeID(pVal) == AXValueGetTypeID(),
                  CFGetTypeID(sVal) == AXValueGetTypeID() else { continue }
            var pos = CGPoint.zero
            var sz = CGSize.zero
            AXValueGetValue(pVal as! AXValue, .cgPoint, &pos)
            AXValueGetValue(sVal as! AXValue, .cgSize, &sz)
            let score = abs(pos.x - Double(win.x)) + abs(pos.y - Double(win.y)) +
                        abs(sz.width - Double(win.width)) + abs(sz.height - Double(win.height))
            if score < bestScore {
                bestScore = score
                bestWin = w
            }
        }
        guard let axWin = bestWin else {
            return (true, win.width, win.height, false, false, "")
        }
        var settable: DarwinBoolean = false
        let isResizable = AXUIElementIsAttributeSettable(axWin, kAXSizeAttribute as CFString, &settable) == .success && settable.boolValue
        if !isResizable {
            return (true, win.width, win.height, false, false, "")
        }
        var newSize = CGSize(width: targetW, height: targetH)
        if let sv = AXValueCreate(.cgSize, &newSize) {
            _ = AXUIElementSetAttributeValue(axWin, kAXSizeAttribute as CFString, sv)
        }
        let after = windowBounds(windowID: win.windowID)
        let appW = after.map { Int($0.size.width.rounded()) } ?? win.width
        let appH = after.map { Int($0.size.height.rounded()) } ?? win.height
        let changed = (appW != win.width || appH != win.height)
        return (true, appW, appH, changed, true, "")
    }

    func fitOverflowingWindows(monitorId: String) -> (ok: Bool, moved: Int, resized: Int, error: String) {
        guard let mon = resolveDisplay(id: monitorId) else {
            return (false, 0, 0, "monitor_not_found")
        }
        let bounds = CGDisplayBounds(mon.displayID)
        let workX = bounds.origin.x
        let workY = bounds.origin.y + (mon.isPrimary ? 28.0 : 0.0)
        let workW = bounds.size.width
        let workH = max(200.0, bounds.size.height - (mon.isPrimary ? 28.0 : 0.0))

        guard AXIsProcessTrusted() else {
            return (true, 0, 0, "")
        }

        var moved = 0
        var resized = 0
        for app in NSWorkspace.shared.runningApplications {
            guard app.activationPolicy == .regular else { continue }
            let axApp = AXUIElementCreateApplication(app.processIdentifier)
            var winListRef: CFTypeRef?
            guard AXUIElementCopyAttributeValue(axApp, kAXWindowsAttribute as CFString, &winListRef) == .success,
                  let axWins = winListRef as? [AXUIElement] else { continue }
            for w in axWins {
                var posRef: CFTypeRef?
                var sizeRef: CFTypeRef?
                guard AXUIElementCopyAttributeValue(w, kAXPositionAttribute as CFString, &posRef) == .success,
                      AXUIElementCopyAttributeValue(w, kAXSizeAttribute as CFString, &sizeRef) == .success,
                      let pVal = posRef, let sVal = sizeRef,
                      CFGetTypeID(pVal) == AXValueGetTypeID(),
                      CFGetTypeID(sVal) == AXValueGetTypeID() else { continue }
                var pos = CGPoint.zero
                var size = CGSize.zero
                AXValueGetValue(pVal as! AXValue, .cgPoint, &pos)
                AXValueGetValue(sVal as! AXValue, .cgSize, &size)
                guard size.width >= 100, size.height >= 100 else { continue }

                let cx = pos.x + size.width * 0.5
                let cy = pos.y + size.height * 0.5
                guard bounds.contains(CGPoint(x: cx, y: cy)) else { continue }

                var newSize = size
                var newPos = pos
                var didResize = false
                var didMove = false

                if newSize.width > workW {
                    newSize.width = workW
                    didResize = true
                }
                if newSize.height > workH {
                    newSize.height = workH
                    didResize = true
                }
                if newPos.x < workX {
                    newPos.x = workX
                    didMove = true
                } else if newPos.x + newSize.width > workX + workW {
                    newPos.x = max(workX, workX + workW - newSize.width)
                    didMove = true
                }
                if newPos.y < workY {
                    newPos.y = workY
                    didMove = true
                } else if newPos.y + newSize.height > workY + workH {
                    newPos.y = max(workY, workY + workH - newSize.height)
                    didMove = true
                }

                if didResize, let sv = AXValueCreate(.cgSize, &newSize) {
                    if AXUIElementSetAttributeValue(w, kAXSizeAttribute as CFString, sv) == .success {
                        resized += 1
                    }
                }
                if didMove, let pv = AXValueCreate(.cgPoint, &newPos) {
                    if AXUIElementSetAttributeValue(w, kAXPositionAttribute as CFString, pv) == .success {
                        moved += 1
                    }
                }
            }
        }
        return (true, moved, resized, "")
    }
}
